/* Audial Synth: drop a sample, run sound2vital, load the returned preset. GPLv3. */
#pragma once

#include "JuceHeader.h"

#include <atomic>
#include "overlay.h"
#include "audial_client.h"
#include "open_gl_image_component.h"
#include "synth_button.h"

class ResynthSection : public Overlay, public FileDragAndDropTarget, public Timer {
  public:
    static constexpr int kPanelWidth = 560;
    // 460 minus the removed base-URL row (kTextEditorHeight + 8 px gap = 38 px); the base URL
    // is baked in at build time now (AudialClient::kAudialApiBaseUrl), not user-entered.
    static constexpr int kPanelHeight = 422;
    static constexpr int kPaddingX = 24;
    static constexpr int kPaddingY = 20;
    static constexpr int kButtonHeight = 32;
    static constexpr int kTextEditorHeight = 30;
    static constexpr int kDropZoneHeight = 110;
    static constexpr double kMaxSampleSeconds = 20.0;
    static constexpr int kPollIntervalMs = 2000;
    static constexpr int kJobTimeoutMs = 300000;
    // Expected job time, calibrated on the 207-source endpoint requalification (2026-09-22,
    // RunPod cpu3c): measured time = 71 + 11.4 * sample seconds at the median; these are the
    // ~80th percentile so the bar usually completes just before the preset arrives.
    static constexpr double kEstimateBaseSeconds = 90.0;
    static constexpr double kEstimatePerSampleSecond = 13.5;
    static constexpr int kProgressBarHeight = 6;

    enum class State { kIdle, kUploading, kSubmitting, kProcessing, kDownloading, kDone, kError };

    class Job : public Thread {
      public:
        Job(ResynthSection* section) : Thread("Audial Resynth Job"), section_(section) { }
        void run() override {
          section_->runJob();
          if (threadShouldExit())
            section_->postState(State::kIdle, "Cancelled");
        }
      private:
        ResynthSection* section_;
    };

    // Runs "Sign in with Audial": opens the browser and waits for the user to approve.
    class SignInJob : public Thread {
      public:
        SignInJob(ResynthSection* section) : Thread("Audial Sign-In"), section_(section) { }
        void run() override { section_->runSignIn(); }
      private:
        ResynthSection* section_;
    };

    // One GET /api/functions/status?function=sound2vital when the panel opens, off the message
    // thread: the answer only drives the ready/warming dot, so a failure is silent.
    class StatusProbe : public Thread {
      public:
        StatusProbe(ResynthSection* section) : Thread("Audial Function Status"), section_(section) { }
        void run() override { section_->runStatusProbe(); }
      private:
        ResynthSection* section_;
    };

    ResynthSection(String name);
    virtual ~ResynthSection();

    void resized() override;
    void setVisible(bool should_be_visible) override;
    void buttonClicked(Button* clicked_button) override;
    void mouseUp(const MouseEvent& e) override;

    bool isInterestedInFileDrag(const StringArray& files) override;
    void filesDropped(const StringArray& files, int x, int y) override;

    static double estimateJobSeconds(double sample_seconds);

    void timerCallback() override;
    void startJob(const File& sample);
    void cancelJob();
    void runJob();
    void runSignIn();
    void runStatusProbe();

  private:
    Rectangle<int> getPanelRect();
    Rectangle<int> getDropRect();
    void browseForSample();
    void releaseChooser();
    void setState(State state, const String& message);
    void postState(State state, const String& message);
    void loadPreset(const File& preset);
    void saveCredentialsFromFields();
    AudialCredentials credentialsInUse();
    void startSignIn();
    void signOut();
    // Shows who is signed in and the controls that go with it. A non-empty message (sign-in
    // progress or its outcome) is shown in place of the account line.
    void refreshAccount(const String& message = String());
    void postAccount(const String& message);
    // Someone signed in or out: shows it, and asks again whether the service is warm (which needs
    // credentials, so signing out hides the answer).
    void accountChanged();
    void setTextColors(OpenGlTextEditor* editor, const String& empty_text);
    void probeFunctionStatus();
    void postFunctionStatus(AudialClient::FunctionStatus status);
    void setFunctionStatus(AudialClient::FunctionStatus status);
    void updateReadinessIndicator();
    bool sampleIsAcceptable(const File& sample, String& reason, double& seconds);

    OpenGlQuad body_;
    OpenGlQuad drop_zone_;
    OpenGlQuad progress_track_;
    OpenGlQuad progress_fill_;
    OpenGlQuad readiness_dot_;
    std::unique_ptr<PlainTextComponent> title_text_;
    std::unique_ptr<PlainTextComponent> help_text_;
    std::unique_ptr<PlainTextComponent> drop_text_;
    std::unique_ptr<PlainTextComponent> status_text_;
    std::unique_ptr<PlainTextComponent> credentials_text_;
    std::unique_ptr<PlainTextComponent> readiness_text_;
    std::unique_ptr<OpenGlTextEditor> user_id_;
    std::unique_ptr<OpenGlTextEditor> api_key_;
    std::unique_ptr<OpenGlToggleButton> browse_button_;
    std::unique_ptr<OpenGlToggleButton> save_button_;
    std::unique_ptr<OpenGlToggleButton> account_button_;
    std::unique_ptr<OpenGlToggleButton> cancel_button_;
    std::unique_ptr<OpenGlToggleButton> close_button_;

    AudioFormatManager format_manager_;
    std::unique_ptr<FileChooser> chooser_;
    Job job_;
    SignInJob sign_in_job_;
    StatusProbe status_probe_;
    // The service readiness shown next to Browse; unknown until the probe answers, and left
    // unknown when there are no credentials to ask with or the route is missing.
    AudialClient::FunctionStatus function_status_;
    File sample_;
    double sample_seconds_ = 0.0;
    double estimate_seconds_ = 0.0;
    std::atomic<uint32> job_started_ms_ { 0 };
    std::atomic<State> state_ { State::kIdle };
    // Handed to AudialClient so a blocked transfer gives up instead of running out
    // the socket timeout; set by cancelJob() and by the destructor.
    std::atomic<bool> cancel_requested_ { false };
    // The same for the status probe, so closing the window does not wait out its socket.
    std::atomic<bool> probe_cancelled_ { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ResynthSection)
};
