/* Audial Synth: drop a sample, run sound2vital, load the returned preset. GPLv3. */
#include "resynth_section.h"

#include "fonts.h"
#include "load_save.h"
#include "skin.h"
#include "synth_base.h"
#include "synth_gui_interface.h"

ResynthSection::ResynthSection(String name) : Overlay(name), body_(Shaders::kRoundedRectangleFragment),
                                              drop_zone_(Shaders::kRoundedRectangleFragment),
                                              progress_track_(Shaders::kRoundedRectangleFragment),
                                              progress_fill_(Shaders::kRoundedRectangleFragment),
                                              readiness_dot_(Shaders::kCircleFragment), job_(this),
                                              sign_in_job_(this), status_probe_(this) {
  format_manager_.registerBasicFormats();
  addOpenGlComponent(&body_);
  addOpenGlComponent(&drop_zone_);
  addOpenGlComponent(&progress_track_);
  addOpenGlComponent(&progress_fill_);
  addOpenGlComponent(&readiness_dot_);
  progress_track_.setVisible(false);
  progress_fill_.setVisible(false);
  readiness_dot_.setVisible(false);

  title_text_ = std::make_unique<PlainTextComponent>("title", "Resynth a sample");
  title_text_->setTextSize(20.0f);
  title_text_->setFontType(PlainTextComponent::kLight);
  addOpenGlComponent(title_text_.get());

  help_text_ = std::make_unique<PlainTextComponent>("help",
      "Drop a one-shot (20 s max). Audial builds an editable patch from it.");
  help_text_->setTextSize(13.0f);
  help_text_->setFontType(PlainTextComponent::kLight);
  addOpenGlComponent(help_text_.get());

  drop_text_ = std::make_unique<PlainTextComponent>("drop", "Drop a .wav / .aif / .flac / .mp3 here, or click Browse");
  drop_text_->setTextSize(14.0f);
  drop_text_->setFontType(PlainTextComponent::kLight);
  addOpenGlComponent(drop_text_.get());

  status_text_ = std::make_unique<PlainTextComponent>("status", "");
  status_text_->setTextSize(13.0f);
  status_text_->setFontType(PlainTextComponent::kLight);
  addOpenGlComponent(status_text_.get());

  credentials_text_ = std::make_unique<PlainTextComponent>("credentials", "Not signed in to Audial");
  credentials_text_->setJustification(Justification::centredLeft);
  credentials_text_->setTextSize(13.0f);
  credentials_text_->setFontType(PlainTextComponent::kLight);
  addOpenGlComponent(credentials_text_.get());

  // Filled in by the /api/functions/status probe when the panel opens; invisible until then.
  readiness_text_ = std::make_unique<PlainTextComponent>("readiness", "");
  readiness_text_->setTextSize(11.0f);
  readiness_text_->setFontType(PlainTextComponent::kLight);
  readiness_text_->setJustification(Justification::centredLeft);
  readiness_text_->setVisible(false);
  addOpenGlComponent(readiness_text_.get());

  user_id_ = std::make_unique<OpenGlTextEditor>("User ID");
  api_key_ = std::make_unique<OpenGlTextEditor>("API Key", L'*');
  for (OpenGlTextEditor* editor : { user_id_.get(), api_key_.get() }) {
    editor->setMultiLine(false);
    addAndMakeVisible(editor);
    addOpenGlComponent(editor->getImageComponent());
  }

  browse_button_ = std::make_unique<OpenGlToggleButton>(TRANS("Browse"));
  save_button_ = std::make_unique<OpenGlToggleButton>(TRANS("Save API key"));
  account_button_ = std::make_unique<OpenGlToggleButton>(TRANS("Sign in with Audial"));
  cancel_button_ = std::make_unique<OpenGlToggleButton>(TRANS("Cancel"));
  close_button_ = std::make_unique<OpenGlToggleButton>(TRANS("Close"));
  browse_button_->setUiButton(true);
  save_button_->setUiButton(false);
  account_button_->setUiButton(true);
  cancel_button_->setUiButton(false);
  close_button_->setUiButton(false);
  for (OpenGlToggleButton* button : { browse_button_.get(), save_button_.get(), account_button_.get(),
                                      cancel_button_.get(), close_button_.get() }) {
    button->addListener(this);
    addAndMakeVisible(button);
    addOpenGlComponent(button->getGlComponent());
  }
  cancel_button_->setVisible(false);
}

ResynthSection::~ResynthSection() {
  chooser_.reset();
  // A window closed mid-transfer still has to wait for the job thread rather than force-kill it
  // while it is blocked in createInputStream(). The cancel flag drops an in-flight upload at the
  // next progress callback and AudialClient::kTimeoutMs (15 s) bounds everything else, so the
  // worst case a host sees here is ~17 s instead of a full minute per request.
  cancel_requested_ = true;
  job_.signalThreadShouldExit();
  job_.notify();
  job_.stopThread(AudialClient::kTimeoutMs + 2000);
  // Same for a sign-in still waiting for the browser: it is normally parked in wait().
  sign_in_job_.signalThreadShouldExit();
  sign_in_job_.notify();
  sign_in_job_.stopThread(AudialDeviceLogin::kTimeoutMs + 2000);
  probe_cancelled_ = true;
  status_probe_.signalThreadShouldExit();
  status_probe_.notify();
  status_probe_.stopThread(AudialClient::kTimeoutMs + 2000);
}

Rectangle<int> ResynthSection::getPanelRect() {
  int x = (getWidth() - kPanelWidth) / 2;
  int y = (getHeight() - kPanelHeight) / 2;
  return Rectangle<int>(x, y, kPanelWidth, kPanelHeight);
}

Rectangle<int> ResynthSection::getDropRect() {
  Rectangle<int> panel = getPanelRect();
  return Rectangle<int>(panel.getX() + kPaddingX, panel.getY() + kPaddingY + 64,
                        panel.getWidth() - 2 * kPaddingX, kDropZoneHeight);
}

void ResynthSection::setTextColors(OpenGlTextEditor* editor, const String& empty_text) {
  editor->setColour(CaretComponent::caretColourId, findColour(Skin::kTextEditorCaret, true));
  editor->setColour(TextEditor::textColourId, findColour(Skin::kPresetText, true));
  editor->setColour(TextEditor::highlightedTextColourId, findColour(Skin::kBodyText, true));
  editor->setColour(TextEditor::highlightColourId, findColour(Skin::kTextEditorSelection, true));
  Colour empty_color = findColour(Skin::kBodyText, true);
  editor->setTextToShowWhenEmpty(empty_text, empty_color.withAlpha(0.5f * empty_color.getFloatAlpha()));
  editor->applyFontToAllText(Fonts::instance()->proportional_light().withPointHeight(14.0f), true);
  editor->redoImage();
}

void ResynthSection::resized() {
  body_.setRounding(findValue(Skin::kBodyRounding));
  body_.setColor(findColour(Skin::kBody, true));
  drop_zone_.setRounding(findValue(Skin::kBodyRounding));
  drop_zone_.setColor(findColour(Skin::kBody, true).overlaidWith(findColour(Skin::kLightenScreen, true)));

  Colour text_color = findColour(Skin::kBodyText, true);
  for (PlainTextComponent* text : { title_text_.get(), help_text_.get(), drop_text_.get(),
                                    status_text_.get(), credentials_text_.get(),
                                    readiness_text_.get() })
    text->setColor(text_color);

  Rectangle<int> panel = getPanelRect();
  body_.setBounds(panel);
  int text_width = panel.getWidth() - 2 * kPaddingX;
  int x = panel.getX() + kPaddingX;
  title_text_->setBounds(x, panel.getY() + kPaddingY, text_width, 28);
  help_text_->setBounds(x, panel.getY() + kPaddingY + 30, text_width, 22);

  Rectangle<int> drop = getDropRect();
  drop_zone_.setBounds(drop);
  drop_text_->setBounds(drop.getX(), drop.getY() + drop.getHeight() / 2 - 24, drop.getWidth(), 22);
  browse_button_->setBounds(drop.getX() + drop.getWidth() / 2 - 60, drop.getBottom() - kButtonHeight - 10, 120, kButtonHeight);

  // Service readiness, immediately right of the action button: an 8 px dot and a short label.
  Rectangle<int> browse = browse_button_->getBounds();
  int dot_size = 8;
  readiness_dot_.setBounds(browse.getRight() + 12, browse.getCentreY() - dot_size / 2, dot_size, dot_size);
  readiness_text_->setBounds(readiness_dot_.getRight() + 6, browse.getCentreY() - 9,
                             drop.getRight() - readiness_dot_.getRight() - 10, 18);

  int status_y = drop.getBottom() + 12;
  status_text_->setBounds(x, status_y, text_width, 22);

  Rectangle<int> bar(x, status_y + 26, text_width, kProgressBarHeight);
  progress_track_.setBounds(bar);
  progress_fill_.setBounds(bar);
  progress_track_.setRounding(kProgressBarHeight / 2.0f);
  progress_fill_.setRounding(kProgressBarHeight / 2.0f);
  progress_track_.setColor(findColour(Skin::kBody, true).overlaidWith(findColour(Skin::kLightenScreen, true)));
  progress_fill_.setColor(findColour(Skin::kWidgetPrimary1, true));

  // Account row: who is signed in on the left, Sign in / Sign out on the right. The API key
  // fields below it are the fallback and only show while nobody is signed in.
  int creds_y = status_y + 40;
  int account_button_width = 170;
  credentials_text_->setBounds(x, creds_y, text_width - account_button_width - 12, kButtonHeight);
  account_button_->setBounds(x + text_width - account_button_width, creds_y, account_button_width, kButtonHeight);
  int field_y = creds_y + kButtonHeight + 8;
  user_id_->setBounds(x, field_y, text_width, kTextEditorHeight);
  api_key_->setBounds(x, field_y + kTextEditorHeight + 8, text_width, kTextEditorHeight);
  setTextColors(user_id_.get(), "or enter an Audial user id");
  setTextColors(api_key_.get(), "and API key");

  int buttons_y = panel.getBottom() - kPaddingY - kButtonHeight;
  int button_width = 140;
  save_button_->setBounds(x, buttons_y, button_width, kButtonHeight);
  cancel_button_->setBounds(panel.getRight() - kPaddingX - 2 * button_width - 12, buttons_y, button_width, kButtonHeight);
  close_button_->setBounds(panel.getRight() - kPaddingX - button_width, buttons_y, button_width, kButtonHeight);

  Overlay::resized();
}

void ResynthSection::setVisible(bool should_be_visible) {
  Overlay::setVisible(should_be_visible);
  if (should_be_visible) {
    AudialCredentials credentials = LoadSave::loadAudialCredentials();
    if (user_id_->getText().isEmpty())
      user_id_->setText(credentials.user_id);
    if (api_key_->getText().isEmpty())
      api_key_->setText(credentials.api_key);
    // Another Audial client may have signed in or out since this panel was last open.
    if (!sign_in_job_.isThreadRunning())
      refreshAccount();
    if (state_ == State::kDone || state_ == State::kError)
      setState(State::kIdle, "");
    probeFunctionStatus();
    Image image(Image::ARGB, 1, 1, false);
    Graphics g(image);
    paintOpenGlChildrenBackgrounds(g);
  }
}

void ResynthSection::buttonClicked(Button* clicked_button) {
  // Every button in this overlay is momentary; without this they latch on after one click.
  clicked_button->setToggleState(false, dontSendNotification);
  if (clicked_button == browse_button_.get())
    browseForSample();
  else if (clicked_button == save_button_.get()) {
    saveCredentialsFromFields();
    probeFunctionStatus();
  }
  else if (clicked_button == account_button_.get()) {
    if (AudialSignIn::load(AudialClient::kAudialApiBaseUrl).valid())
      signOut();
    else
      startSignIn();
  }
  else if (clicked_button == cancel_button_.get())
    cancelJob();
  else if (clicked_button == close_button_.get())
    setVisible(false);
}

void ResynthSection::mouseUp(const MouseEvent& e) {
  if (!getPanelRect().contains(e.getPosition()) && job_.isThreadRunning() == false)
    setVisible(false);
}

bool ResynthSection::isInterestedInFileDrag(const StringArray& files) {
  if (files.size() != 1)
    return false;
  StringArray wildcards;
  wildcards.addTokens(format_manager_.getWildcardForAllFormats(), ";", "\"");
  for (const String& wildcard : wildcards) {
    if (files[0].matchesWildcard(wildcard, true))
      return true;
  }
  return false;
}

void ResynthSection::filesDropped(const StringArray& files, int x, int y) {
  if (files.size() == 1)
    startJob(File(files[0]));
}

void ResynthSection::browseForSample() {
  if (chooser_ != nullptr)
    return;
  chooser_ = std::make_unique<FileChooser>("Choose a sample", File(), format_manager_.getWildcardForAllFormats());
  Component::SafePointer<ResynthSection> safe(this);
  chooser_->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                        [safe](const FileChooser& chooser) {
                          if (safe == nullptr)
                            return;
                          File result = chooser.getResult();
                          if (result.existsAsFile())
                            safe.getComponent()->startJob(result);
                          MessageManager::callAsync([safe] {
                            if (safe != nullptr)
                              safe.getComponent()->releaseChooser();
                          });
                        });
}

void ResynthSection::releaseChooser() {
  chooser_.reset();
}

void ResynthSection::saveCredentialsFromFields() {
  LoadSave::saveAudialCredentials(user_id_->getText().trim().toStdString(),
                                  api_key_->getText().trim().toStdString());
  setState(state_, "API key saved");
}

AudialCredentials ResynthSection::credentialsInUse() {
  return AudialSignIn::inUse(LoadSave::loadAudialCredentials());
}

void ResynthSection::refreshAccount(const String& message) {
  AudialSignIn sign_in = AudialSignIn::load(AudialClient::kAudialApiBaseUrl);
  bool signed_in = sign_in.valid();
  bool waiting = sign_in_job_.isThreadRunning();

  if (message.isNotEmpty())
    credentials_text_->setText(message);
  else if (signed_in)
    credentials_text_->setText("Signed in as " + (sign_in.email.isNotEmpty() ? sign_in.email : String("your Audial account")));
  else
    credentials_text_->setText("Not signed in to Audial");

  account_button_->setText(signed_in ? TRANS("Sign out") : TRANS("Sign in with Audial"));
  account_button_->setEnabled(signed_in || !waiting);
  // An API key is only used while nobody is signed in, so only offered then.
  user_id_->setVisible(!signed_in);
  api_key_->setVisible(!signed_in);
  save_button_->setVisible(!signed_in);
  repaint();
}

void ResynthSection::postAccount(const String& message) {
  Component::SafePointer<ResynthSection> safe(this);
  MessageManager::callAsync([safe, message] {
    if (safe != nullptr)
      safe.getComponent()->refreshAccount(message);
  });
}

void ResynthSection::accountChanged() {
  refreshAccount();
  probeFunctionStatus();
}

void ResynthSection::startSignIn() {
  if (sign_in_job_.isThreadRunning())
    return;
  sign_in_job_.startThread();
  refreshAccount("Opening your browser...");
}

void ResynthSection::signOut() {
  AudialSignIn sign_in = AudialSignIn::load(AudialClient::kAudialApiBaseUrl);
  AudialSignIn::clear();
  if (sign_in.valid()) {
    // Disconnects this computer on the server too. Off the message thread: signing out must
    // not wait for the network.
    String api_key = sign_in.api_key;
    Thread::launch([api_key] { AudialDeviceLogin::revoke(AudialClient::kAudialApiBaseUrl, api_key); });
  }
  accountChanged();
}

void ResynthSection::runSignIn() {
  String base_url = AudialClient::kAudialApiBaseUrl;
  AudialDeviceLogin::Pending pending = AudialDeviceLogin::start(base_url, "audial-synth");
  if (sign_in_job_.threadShouldExit())
    return;
  if (!pending.ok()) {
    postAccount("Could not reach Audial. Check your connection");
    return;
  }

  String url = pending.verification_url;
  MessageManager::callAsync([url] { URL(url).launchInDefaultBrowser(); });
  postAccount("Approve in your browser. Code: " + pending.user_code);

  uint32 started = Time::getMillisecondCounter();
  while (Time::getMillisecondCounter() - started < (uint32)pending.expires_in_seconds * 1000) {
    sign_in_job_.wait(pending.interval_seconds * 1000);
    if (sign_in_job_.threadShouldExit())
      return;
    AudialDeviceLogin::PollResult result = AudialDeviceLogin::poll(base_url, pending.device_code);
    if (result.state == AudialDeviceLogin::State::kPending)
      continue;
    if (result.state == AudialDeviceLogin::State::kApproved) {
      if (result.sign_in.save(base_url)) {
        Component::SafePointer<ResynthSection> safe(this);
        MessageManager::callAsync([safe] {
          if (safe != nullptr)
            safe.getComponent()->accountChanged();
        });
      }
      else
        postAccount("Signed in, but it could not be saved on this computer");
    }
    else if (result.state == AudialDeviceLogin::State::kDenied)
      postAccount("Sign-in was cancelled in the browser");
    else if (result.state == AudialDeviceLogin::State::kExpired)
      postAccount("The sign-in expired. Try again");
    else
      postAccount("Sign-in failed. Try again");
    return;
  }
  postAccount("The sign-in expired. Try again");
}

double ResynthSection::estimateJobSeconds(double sample_seconds) {
  return kEstimateBaseSeconds + kEstimatePerSampleSecond * jmax(0.0, sample_seconds);
}

void ResynthSection::timerCallback() {
  double elapsed = (Time::getMillisecondCounter() - job_started_ms_.load()) / 1000.0;
  double fraction = estimate_seconds_ > 0.0 ? jmin(1.0, elapsed / estimate_seconds_) : 0.0;
  // Quad coordinates run -1..1; the fill grows from the left and parks at 100 % until the
  // preset actually arrives.
  progress_fill_.setQuad(0, -1.0f, -1.0f, 2.0f * (float)fraction, 2.0f);
}

bool ResynthSection::sampleIsAcceptable(const File& sample, String& reason, double& seconds) {
  std::unique_ptr<AudioFormatReader> reader(format_manager_.createReaderFor(sample));
  if (reader == nullptr) {
    reason = "Could not read " + sample.getFileName();
    return false;
  }
  seconds = reader->lengthInSamples / reader->sampleRate;
  if (seconds > kMaxSampleSeconds) {
    reason = "Sample is " + String(seconds, 1) + " s; the limit is 20 s";
    return false;
  }
  if (reader->lengthInSamples < 256) {
    reason = "Sample is too short";
    return false;
  }
  return true;
}

void ResynthSection::startJob(const File& sample) {
  if (job_.isThreadRunning()) {
    setState(state_, "A job is already running");
    return;
  }
  String reason;
  double seconds = 0.0;
  if (!sampleIsAcceptable(sample, reason, seconds)) {
    setState(State::kError, reason);
    return;
  }
  // Not signed in: whatever is in the key fields is what the job uses, saved or not.
  if (!AudialSignIn::load(AudialClient::kAudialApiBaseUrl).valid())
    saveCredentialsFromFields();
  if (!credentialsInUse().complete()) {
    setState(State::kError, "Sign in with Audial first");
    return;
  }
  sample_ = sample;
  cancel_requested_ = false;
  sample_seconds_ = seconds;
  estimate_seconds_ = estimateJobSeconds(seconds);
  job_started_ms_ = Time::getMillisecondCounter();
  progress_fill_.setQuad(0, -1.0f, -1.0f, 0.0f, 2.0f);
  startTimerHz(10);
  setState(State::kUploading, "Uploading " + sample.getFileName() + "...");
  job_.startThread();
}

void ResynthSection::cancelJob() {
  // Non-blocking: runJob() is usually parked in AudialClient's blocking network call
  // (up to AudialClient::kTimeoutMs), so stopThread() here would freeze the UI and then
  // pthread_cancel a thread on a live socket. Signal + wake it and let Job::run() report
  // "Cancelled" itself once runJob() actually returns.
  cancel_requested_ = true;
  job_.signalThreadShouldExit();
  job_.notify();
  setState(State::kIdle, "Cancelling...");
}

void ResynthSection::setState(State state, const String& message) {
  state_ = state;
  status_text_->setText(message);
  bool running = state == State::kUploading || state == State::kSubmitting ||
                 state == State::kProcessing || state == State::kDownloading;
  cancel_button_->setVisible(running);
  browse_button_->setVisible(!running);
  progress_track_.setVisible(running);
  progress_fill_.setVisible(running);
  updateReadinessIndicator();
  if (!running)
    stopTimer();
  repaint();
}

void ResynthSection::postState(State state, const String& message) {
  Component::SafePointer<ResynthSection> safe(this);
  MessageManager::callAsync([safe, state, message] {
    if (safe != nullptr)
      safe.getComponent()->setState(state, message);
  });
}

void ResynthSection::probeFunctionStatus() {
  // Only ask when there is something to ask with: the route needs user auth, and a panel
  // without credentials (none entered yet, or just signed out) should not show a misleading dot.
  if (!credentialsInUse().complete()) {
    setFunctionStatus(AudialClient::FunctionStatus());
    return;
  }
  if (status_probe_.isThreadRunning())
    return;
  probe_cancelled_ = false;
  status_probe_.startThread();
}

void ResynthSection::runStatusProbe() {
  AudialCredentials credentials = credentialsInUse();
  if (!credentials.complete())
    return;
  AudialClient client(credentials);
  client.setCancelFlag(&probe_cancelled_);
  HttpResult result = client.getFunctionStatus(AudialClient::kResynthFunction);
  if (status_probe_.threadShouldExit())
    return;
  // A 404 from an API that does not serve this route yet, any other error, or a body that
  // does not carry "warm" all leave the status unknown, and unknown hides the indicator.
  AudialClient::FunctionStatus status;
  if (result.ok())
    status = AudialClient::parseFunctionStatus(result.body, AudialClient::kResynthFunction);
  postFunctionStatus(status);
}

void ResynthSection::postFunctionStatus(AudialClient::FunctionStatus status) {
  Component::SafePointer<ResynthSection> safe(this);
  MessageManager::callAsync([safe, status] {
    if (safe == nullptr)
      return;
    // The user may have signed out while the request was in flight.
    if (safe.getComponent()->credentialsInUse().complete())
      safe.getComponent()->setFunctionStatus(status);
  });
}

void ResynthSection::setFunctionStatus(AudialClient::FunctionStatus status) {
  function_status_ = status;
  updateReadinessIndicator();
  repaint();
}

void ResynthSection::updateReadinessIndicator() {
  State state = state_.load();
  bool running = state == State::kUploading || state == State::kSubmitting ||
                 state == State::kProcessing || state == State::kDownloading;
  // The indicator describes the service before a job is submitted; once one is running the
  // status line carries the warm-up phase itself, and Browse (what it points at) is hidden.
  bool show = function_status_.known && !running;
  if (show) {
    readiness_text_->setText(function_status_.warm ? "Ready" : "Warming up");
    // Green for a warm worker, amber for a cold one: the skin has no semantic pair for this,
    // and these read the same on every shipped skin.
    readiness_dot_.setColor(function_status_.warm ? Colour(0xff4ec46e) : Colour(0xffe8a33d));
  }
  readiness_dot_.setVisible(show);
  readiness_text_->setVisible(show);
}

void ResynthSection::runJob() {
  AudialClient client(credentialsInUse());
  client.setCancelFlag(&cancel_requested_);
  String exe_id = Uuid().toDashedString();
  String filename = AudialClient::sanitizeFilename(sample_.getFileName());

  HttpResult upload = client.uploadReference(sample_, exe_id, filename);
  if (job_.threadShouldExit()) return;
  if (!upload.ok()) {
    postState(State::kError, "Upload failed: " + upload.describe());
    return;
  }
  String file_url = AudialClient::parseUrl(upload.body);
  if (file_url.isEmpty()) {
    postState(State::kError, "Upload returned no URL");
    return;
  }

  postState(State::kSubmitting, "Submitting to Audial...");
  HttpResult run = client.runSound2Vital(filename, file_url);
  if (job_.threadShouldExit()) return;
  if (!run.ok()) {
    postState(State::kError, "Run failed: " + run.describe());
    return;
  }
  String job_exe_id = AudialClient::parseExeId(run.body);
  if (job_exe_id.isEmpty()) {
    postState(State::kError, "Run returned no execution id");
    return;
  }

  uint32 started = Time::getMillisecondCounter();
  AudialClient::ExecutionStatus status;
  while (true) {
    if (job_.threadShouldExit()) return;
    if (Time::getMillisecondCounter() - started > (uint32)kJobTimeoutMs) {
      postState(State::kError, "Timed out after 5 minutes; the job keeps running on the server");
      return;
    }
    job_.wait(kPollIntervalMs);
    if (job_.threadShouldExit()) return;
    HttpResult poll = client.getExecution(job_exe_id);
    if (!poll.ok()) {
      postState(State::kProcessing, "Waiting (" + poll.describe() + ")");
      continue;
    }
    status = AudialClient::parseExecution(poll.body);
    if (status.state == "completed" && status.preset_url.isNotEmpty())
      break;
    if (status.state == "failed") {
      postState(State::kError, status.error);
      return;
    }
    // A cold endpoint: the API writes execution.warmup.state and keeps it current, so say
    // what is happening instead of counting against an estimate that does not include the
    // machine starting up. Warm jobs carry no warmup object and keep the elapsed/estimate
    // line below; so do the "cold" and "done" phases, which have no message of their own.
    String warmup_message = AudialClient::warmupMessage(status.warmup_state);
    if (warmup_message.isNotEmpty()) {
      postState(State::kProcessing, warmup_message);
      continue;
    }
    int seconds = (int)((Time::getMillisecondCounter() - job_started_ms_.load()) / 1000);
    int expected = (int)estimate_seconds_;
    String tail = seconds <= expected ? " of about " + String(expected) + " s" : " (taking longer than usual)";
    postState(State::kProcessing, "Processing... " + String(seconds) + " s" + tail);
  }

  postState(State::kDownloading, "Downloading preset...");
  File folder = LoadSave::getUserPresetDirectory().getChildFile("Resynth");
  String stamp = Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
  File preset = folder.getChildFile(sample_.getFileNameWithoutExtension().retainCharacters(
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") + "_" + stamp + ".vital");
  if (!client.downloadToFile(status.preset_url, preset)) {
    postState(State::kError, "Preset download failed");
    return;
  }
  if (job_.threadShouldExit()) return;

  Component::SafePointer<ResynthSection> safe(this);
  MessageManager::callAsync([safe, preset] {
    if (safe != nullptr)
      safe.getComponent()->loadPreset(preset);
  });
}

void ResynthSection::loadPreset(const File& preset) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr) {
    setState(State::kError, "No synth to load into");
    return;
  }
  std::string error;
  if (!parent->getSynth()->loadFromFile(preset, error)) {
    setState(State::kError, "Preset load failed: " + String(error));
    return;
  }
  parent->externalPresetLoaded(preset);
  setState(State::kDone, "Loaded " + preset.getFileName());
  setVisible(false);
}
