# Build notes

## 2026-09-16 macOS baseline

- Xcode: `Xcode 26.6` / `Build version 17F113` (output of `xcodebuild -version`), macOS arm64 (Apple Silicon)
- Command: `scripts/build_macos.sh Release Vial`
- Result: standalone, VST3 and AU built with `NO_AUTH=1`. Three `** BUILD SUCCEEDED **`.
  - `plugin/builds/osx/build/Release/Vial.vst3`
  - `plugin/builds/osx/build/Release/Vial.component`
  - `plugin/builds/osx/build/Release/libVial.a`
  - `standalone/builds/osx/build/Release/Vial.app`
- Fixes applied: four, all in `scripts/build_macos.sh` (xcodebuild settings). No source change was
  needed: `third_party/JUCE` and both `Vial.xcodeproj/project.pbxproj` files are untouched, and the
  firebase link fallback from the task brief's Step 3 was not needed (with `NO_AUTH=1` nothing
  references firebase and neither project lists a firebase framework in a Frameworks build phase).

### Environment prerequisite (machine setup, not a repo change)

`xcodebuild` refused to build anything on this machine:

```
[MT] DVTPlugInLoading: Failed to load code for plug-in com.apple.dt.IDESimulatorFoundation ...
Library not loaded: /Library/Developer/PrivateFrameworks/CoreSimulator.framework/Versions/A/CoreSimulator
xcodebuild failed to load a required plug-in. Ensure your system frameworks are up-to-date by
running 'xcodebuild -runFirstLaunch'
```

`/Library/Developer/PrivateFrameworks` did not exist (Xcode's first-launch components had never been
installed). Fixed once, machine-wide, with:

```bash
xcodebuild -runFirstLaunch      # "Install Succeeded"; creates /Library/Developer/PrivateFrameworks
```

This also explains why `xcodebuild -list` was failing on this machine; it works now.

### Fix 1 - code signing

Error:

```
Vial.xcodeproj: error: No signing certificate "Mac Development" found: No "Mac Development"
signing certificate matching team ID "EFXDM6K3KJ" with a private key was found.
(in target 'Vial - VST3' from project 'Vial')
```

Upstream signs with Vital Audio's Apple team. Build ad-hoc signed instead (still a valid signature,
which arm64 requires); the products are for local development only.

```diff
-FLAGS=(ARCHS=arm64 ONLY_ACTIVE_ARCH=YES GCC_TREAT_WARNINGS_AS_ERRORS=NO
-       GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NO_AUTH=1')
+FLAGS=(ARCHS=arm64 ONLY_ACTIVE_ARCH=YES GCC_TREAT_WARNINGS_AS_ERRORS=NO
+       GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NO_AUTH=1'
+       CODE_SIGN_IDENTITY=- CODE_SIGN_STYLE=Manual DEVELOPMENT_TEAM=
+       PROVISIONING_PROFILE_SPECIFIER=)
```

Result: `codesign -dv` on `Vial.app` reports `Signature=adhoc`, `flags=0x10002(adhoc,runtime)`.

### Fix 2 - build-system dependency cycle on "/"

Error:

```
error: Cycle inside a single target; building could produce unreliable results.
...
node: .../plugin/builds/osx/build/EagerLinkingTBDs/Release ->
command: P0:::CreateBuildDirectory .../plugin/builds/osx/build ->
CYCLE POINT ->
node: / ->
```

The plugin project sets `DEPLOYMENT_LOCATION = YES` with `DSTROOT = /` so that built plug-ins are
installed straight into `$(HOME)/Library/Audio/Plug-Ins/...`. The current Xcode build system turns
that into a `CreateBuildDirectory /` task and deadlocks against the project's own build directory.
Turning deployment off keeps the products in `build/$CONFIG`, which is where the plan expects them.

```diff
        PROVISIONING_PROFILE_SPECIFIER=
+       DEPLOYMENT_LOCATION=NO)
```

(The standalone project does not set `DEPLOYMENT_LOCATION`, so this is a no-op there.)

### Fix 3 - VST2 SDK headers missing

Error:

```
third_party/JUCE/modules/juce_audio_plugin_client/VST3/juce_VST3_Wrapper.cpp:69:11:
fatal error: 'pluginterfaces/vst2.x/vstfxstore.h' file not found
```

JUCE 6.0.5 defaults `JUCE_VST3_CAN_REPLACE_VST2` to 1, which pulls in the VST2 SDK. Only
`third_party/VST_SDK/VST3_SDK` is vendored (no VST2 SDK, and no VST2 build is shipped), so the
feature is switched off rather than patching JUCE:

```diff
-       GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NO_AUTH=1'
+       GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NO_AUTH=1 JUCE_VST3_CAN_REPLACE_VST2=0'
```

Behaviour difference: the VST3 no longer advertises itself as a replacement for a VST2 build of the
same plug-in. Nothing else changes. The Linux and test builds need the same define.

### Fix 4 - none needed in third_party/JUCE

JUCE 6.0.5 compiled against the macOS 26.5 SDK with warnings only (deprecated `_Master` CoreAudio
element names, deprecated `operator""` spacing, `MACOSX_DEPLOYMENT_TARGET` 10.12 below the supported
10.13 floor). No JUCE source file needed editing.

### Authentication is compiled out

`NO_AUTH=1` makes `#if NDEBUG && !NO_AUTH` false in `src/common/authentication.h`,
`src/interface/editor_sections/authentication_section.{h,cpp}` and `full_interface.cpp:213`, so the
`AuthenticationSection` is never constructed. Verified on the built binaries:

```
Vial.app/Contents/MacOS/Vial          authentication: 0   account.vital.audio: 0   undefined firebase symbols: 0
Vial.vst3/Contents/MacOS/Vial         authentication: 0   account.vital.audio: 0
Vial.component/Contents/MacOS/Vial    authentication: 0   account.vital.audio: 0
```

### Standalone launch check

Run headlessly (this session has no screen to look at), instead of `open ...Vial.app`:

```bash
standalone/builds/osx/build/Release/Vial.app/Contents/MacOS/Vial &   # pid 72193
sleep 8; pgrep -fl "Vial.app"                                        # still alive
pkill -f "Vial.app/Contents/MacOS/Vial"
```

Observed: the process started, stayed alive for ~10 s, wrote nothing to stdout/stderr, and exited
only when killed. Combined with the string checks above, no login / "work offline" prompt can be
shown. The on-screen keyboard and About panel were not clicked - that still needs a human with a
display.

## Task 3 - rename to Audial Synth (brief sed adaptations)

The rename seds in the task brief are recorded here where the tree's actual text differed and an
equivalent edit was made by hand.

- `PRODUCT_NAME = Vial\b` / `PRODUCT_NAME = Vital\b` never matched: BSD `sed` has no `\b`, and the
  pbxproj lines are quoted (`PRODUCT_NAME = "Vial";`). Replaced `PRODUCT_NAME = "Vial"` /
  `"Vital"` / `"VitalTests"` literally instead.
- The pbxproj files carry more shipped names than the brief's list: product paths (`Vial.vst`,
  `Vial.vst3`, `Vial.component`, `Vial.appex`, `Vial.app`, `Vital.app`), the shared static library
  (`libVial.a`, `-lVial`), `name = Vial;` / `name = Vital;`, `ORGANIZATIONNAME`, and the AU
  post-build `auval -v aumu Vita Tyte` on `Components/Vital.component`. All renamed, otherwise the
  Step 2 grep does not come back clean and the AU post-build step validates the wrong component.
- `s/Vial/Audial Synth/g` over the Info plists would have corrupted the AudioComponents block: the
  AU `subtype` must stay a four-character code and the `factoryFunction` must match
  `JucePlugin_AUExportPrefix`. Set explicitly instead: `manufacturer` `Open` -> `Audi`, `subtype`
  `Vial` -> `AuSy`, `factoryFunction` `vialFactory` -> `AudialSynthAUFactory` (and
  `vialFactoryAUv3` -> `AudialSynthAUFactoryAUv3`). `auval -v aumu AuSy Audi` fails without this.
- Bundle identifiers the brief's sed did not cover: `audio.vital.standalone` ->
  `ai.audialmusic.synth.standalone`, `audio.vital.tests` -> `ai.audialmusic.synth.tests`,
  `org.tytel.vital` (headless) -> `ai.audialmusic.synth.headless`.
- `JucePlugin_LV2URI` is not in `plugin/JuceLibraryCode/JucePluginDefines.h`; it is a `-D` flag in
  `plugin/builds/linux_lv2/Makefile.binary`. Set there to `https://audialmusic.ai/synth`.
- `standalone/builds/linux/Makefile` has `JUCE_TARGET_APP := vial`, not `vital`; `tests` has
  `JUCE_TARGET_CONSOLEAPP := vital_tests`. Both renamed (`audialsynth`, `audialsynth_tests`).
  `plugin/builds/linux_lv2/Makefile.binary` also carried `Vial.so` / `Vial.a` targets.
- The `.jucer` sed order matters: `pluginName="Vial"` contains `name="Vial"`, so the plugin-specific
  keys must be replaced before the bare `name=` ones. Also renamed in the jucers, beyond the brief:
  most `targetName=` attributes, `companyCopyright`, the `tytel.org` NSAppTransportSecurity exception
  domain (now `audialmusic.ai`, also in the generated osx plists), and the JACK/ALSA client-name
  defines. The original pass missed the lowercase `LINUX_MAKE` `<CONFIGURATION>` `targetName=`
  attributes in `headless/vital.jucer`, `standalone/vital.jucer` and `tests/vital.jucer`
  (`targetName="vital"`, `targetName="vial"`, `targetName="vital_tests"`); those were fixed in Task 3
  fix round 1 to `targetName="audialsynth"` / `targetName="audialsynth_tests"`, matching the
  `JUCE_TARGET_APP` / `JUCE_TARGET_CONSOLEAPP` values already used by the hand-maintained Linux
  Makefiles.
- Extra source strings the brief's list missed but its own grep flags:
  `download_section.cpp` install folder `"Vial"`, `full_interface.cpp` OpenGL warning `"Vial
  requires OpenGL version: "`, plus (found by a wider grep) `load_save.cpp`
  `kLinuxUserDataDirectory` / `XDG_DATA_HOME` child `vital`, the `"Vial Auth Init Thread"` name in
  `authentication_section.h`, and `handleVitalCrash` in `src/standalone/main.cpp`.
- The brief's Step 3 grep lists a root `*.jucer`; there is no `.jucer` at the repo root, so only
  `*/vital.jucer` was grepped.

### Deliberately left alone

- `.vital` / `.vitalbank` / `.vitaltable` / `.vitalskin` file extensions and the `clm ` wavetable
  marker: file-format identifiers, not brand names; renaming them breaks existing preset files.
- `icons/vital_*.svg`, `images/vital*.png|xpm` source file names. The Linux `make install` copies
  them out under `$(PROGRAM)` (now `audialsynth.png` / `audialsynth.xpm`), so nothing ships as
  "vital"; only the in-repo source names remain.
- `plugin|standalone|headless|tests/vital.jucer` file names (the brief says these stay).
- `plugin/builds/{vs17,vs19,iOS}` and `standalone|tests/builds/vs*`: Windows and iOS exporters that
  no task builds. They still carry `Vial`/`Vital` names and will need the same rename before any
  Windows or iOS build is shipped.
- `headless/builds/osx/Vital.entitlements`: orphaned, referenced by nothing.

### Task 3 verification

```
scripts/build_macos.sh Release AudialSynth   -> ** BUILD SUCCEEDED **, products:
  plugin/builds/osx/build/Release/{AudialSynth.component,AudialSynth.vst3,libAudialSynth.a}
  standalone/builds/osx/build/Release/AudialSynth.app
plutil VST3   CFBundleIdentifier ai.audialmusic.synth            CFBundleName "Audial Synth"
plutil AU     manufacturer Audi  subtype AuSy  factoryFunction AudialSynthAUFactory
plutil App    CFBundleIdentifier ai.audialmusic.synth.standalone CFBundleName "Audial Synth"
standalone launched headlessly, stayed alive past 8 s, killed
auval -v aumu AuSy Audi -> AU VALIDATION SUCCEEDED.
```

The header/about logo now draws the Audial wave mark (`Paths::vitalV()` parses the concatenated
`d` data of `txt2vox_gui/vst3/Resources/brand/wave.svg`); this was not looked at on screen.

## Task 4 - Linux VST3 in Docker (Ubuntu 22.04, headless load check)

- `plugin/JuceLibraryCode/AppConfig.h` now defines `JUCE_VST3_CAN_REPLACE_VST2 0` (it was left
  commented out, so JUCE 6.0.5 defaulted it to 1 and `juce_VST3_Wrapper.cpp` tried to include the
  VST2 SDK, which is not vendored - only `third_party/VST_SDK/VST3_SDK` exists). Setting it in
  `AppConfig.h` fixes it for every exporter instead of per build script; the equivalent
  `JUCE_VST3_CAN_REPLACE_VST2=0` flag stays in `scripts/build_macos.sh` as a harmless duplicate.

### Linux Makefile changes (Step 1)

`plugin/builds/linux_vst/Makefile` and `standalone/builds/linux/Makefile`: `-DREQUIRE_AUTH=1` ->
`-DNO_AUTH=1` (Debug and Release), and the firebase/libsecret include path, library path and
`-lfirebase_auth -lfirebase_app -lsecret-1 -lglib-2.0` link flags dropped.

```
grep -c "NO_AUTH=1"  -> plugin 2, standalone 2
grep -c "firebase"   -> plugin 0, standalone 0
```

`-I../../../third_party/VST_SDK/VST2_SDK` is left in place: the directory does not exist, and a
missing `-I` directory is not an error for gcc.

### Fix 5 - LTO link dies with "write jobserver: Bad file descriptor" (GNU make 4.3 + GCC 11)

Error from the first Docker build (`make vst3 CONFIG=Release -j"$(nproc)"`, Ubuntu 22.04):

```
make[2]: *** write jobserver: Bad file descriptor.  Stop.
lto-wrapper: fatal error: make returned 2 exit status
compilation terminated.
/usr/bin/ld: error: lto-wrapper failed
collect2: error: ld returned 1 exit status
make[1]: *** [Makefile:176: build/AudialSynth.vst3/Contents/x86_64-linux/AudialSynth.so] Error 1
```

The Release Linux configs link with `-flto`, so GCC's `lto-wrapper` runs its own `make` for the
LTRANS phase. GNU make 4.3 (jammy) only hands the jobserver file descriptors to recipes it considers
recursive; for every other recipe it still exports `--jobserver-auth=R,W` in `MAKEFLAGS` but closes
the descriptors, so `lto-wrapper`'s sub-make fails. The fix is the documented one: mark the final
link recipes recursive with a leading `+`.

```diff
-	$(V_AT)$(CXX) -o $(JUCE_OUTDIR)/$(JUCE_TARGET_VST3) ...
+	+$(V_AT)$(CXX) -o $(JUCE_OUTDIR)/$(JUCE_TARGET_VST3) ...
```

Applied at first to only the four `$(CXX) -o` link recipes in `plugin/builds/linux_vst/Makefile`
and `standalone/builds/linux/Makefile` (VST, VST3, Standalone plug-in, and the standalone app);
`tests/builds/linux/Makefile`, `headless/builds/linux/Makefile` and
`plugin/builds/linux_lv2/Makefile.binary` were missed and would still have died on a parallel
Release link. The final-review wave added the `+` there too, so all seven link recipes in the Linux
Makefiles now carry it.
Nothing else changes for a real build: the same command line is run, with the jobserver descriptors
kept open. The one documented side effect of `+` is that `make -n` now actually runs those link
commands instead of only printing them (GNU make always executes `+` lines, even in dry-run mode);
no build path uses `make -n`.

### Fix 6 - verify stage runtime packages

`python /verify_vst3.py` failed twice before the plug-in was even reached:

```
ImportError: libatomic.so.1: cannot open shared object file: No such file or directory
xvfb-run: error: xauth command not found
```

`pedalboard`'s native extension needs `libatomic1`, and `xvfb-run` needs `xauth` (Debian's `xvfb`
package does not pull it in). Both added to the verify stage's `apt-get install` list in
`docker/Dockerfile.linux-vst3`.

### Fix 7 - out-of-bounds parameter-text lookup crashed every host that enumerates parameters

With the plug-in built, `load_plugin` segfaulted:

```
Fatal Python error: Segmentation fault
Current thread 0x00007ffffee86740 (most recent call first):
  File ".../pedalboard/_pedalboard.py", line 256 in get_text_for_raw_value
  File ".../pedalboard/_pedalboard.py", line 301 in __init__
  File ".../pedalboard/_pedalboard.py", line 669 in _get_parameters
  File ".../pedalboard/_pedalboard.py", line 656 in parameters
  File ".../pedalboard/_pedalboard.py", line 637 in __set_initial_parameter_values__
  File ".../pedalboard/_pedalboard.py", line 818 in load_plugin
```

Cause (upstream, not something Tasks 1-3 introduced). `ValueBridge::getText`
(`src/plugin/value_bridge.h`) answers a host's "what does this value read as?" with

```cpp
result = details_.string_lookup[std::max<int>(0, std::min(adjusted, details_.max))];
```

i.e. it assumes every `string_lookup` table has `max + 1` entries. pedalboard probes each parameter
at 1001 raw values from 0.0 to 1.0, so it asks for the text at `max` for all 2852 parameters, and
four parameters break that assumption - the read runs past the end of a `const std::string[]` and
dereferences garbage. The first one hit was `Filter 1 Style`. An audit of every indexed parameter
against its table found exactly four, all fixed at the data end so that no parameter range and no
existing display string changes:

| parameter | max | table | entries | fix |
| --- | --- | --- | --- | --- |
| `filter_*_style` | 9 | `kFilterStyleNames` | 5 | padded the table to 10 (`Style 6` … `Style 10`) |
| `osc_*_view_2d` | 2 | `kOffOnNames` | 2 | table changed to `kWavetableDimensionNames` (`3D`/`2D`/`SP`), which is what the control actually means |
| `view_spectrogram` | 2 | `kOffOnNames` | 2 | max 2 -> 1; it is a toggle (`HeaderSection` reads it through a `SynthButton`) |
| `destination`, `sample_destination` | `kNumSourceDestinations + kNumEffects` (14) | `kDestinationNames` | 14 (0-13) | max -> `... - 1`; off-by-one, index 14 named nothing and routed nowhere |

The style range stays 0-9 because it has to cover every filter model (comb uses style 5); the
per-model names the GUI shows (`FilterSection::getStyleName`) are unaffected, as they index the
model's own table. Note that `destination`, `sample_destination` and `view_spectrogram` each lost
one step of range here, so their host-normalised automation values differ from the upstream build's
by one step; raw preset values are unaffected, since the removed index was never reachable or
routed. Nothing in `src/synthesis/` was touched. After the fix, sweeping all 2852
parameters x 1001 raw values through `get_text_for_raw_value` completes cleanly:

```
params: 2852
ALL 2852 PARAMS SWEPT OK
```

### Task 4 result

```
scripts/build_linux_vst3.sh
...
#18 [verify 6/6] RUN python /verify_vst3.py ... || xvfb-run -a python /verify_vst3.py ...
#18 2.454 rendered shape=(2, 66150) peak=0.3618
#18 2.454 OK
#13 exporting to client directory
#13 copying files 13.09MB done
AudialSynth.so
```

- `xvfb` was **not** needed: the first (no-display) `python /verify_vst3.py` succeeds, so the `||`
  fallback never runs. `xvfb` and `xauth` stay in the image as a safety net for other hosts.
- Exported bundle: `docker/out/AudialSynth.vst3/Contents/x86_64-linux/AudialSynth.so`,
  13,086,448 bytes, `ELF 64-bit LSB shared object, x86-64 ... not stripped`.
- `ldd` lists `libasound`, `libfreetype`, `libcurl`, `libGL`, `libstdc++`, `libm`, `libgcc_s`,
  `libc` - no `libsecret`, `libglib` or firebase. `grep -ac` on the binary: `authentication` 0,
  `account.vital.audio` 0, `firebase` 0, `libsecret` 0, `Audial Synth` 3.
- Emulated amd64 on this Apple Silicon Mac runs under Rosetta, so the whole clean pipeline (apt,
  compile, LTO link, pip, verify) takes about 5 minutes, not the 30-90 the brief expected.

### Candidate PLUGIN_COMMIT

`33720828f50324c7330cd2751e82cc83fabb21d8` (`build: Linux VST3 without auth libraries, Docker build
and headless load check`) is the first candidate `PLUGIN_COMMIT` for the microservice image
(`genetic_vital` plan Task 8).

## Task 6 - first build of the unit test console app (`scripts/run_tests_macos.sh`)

`tests/builds/osx/AudialSynthTests.xcodeproj` had not been built in this fork before Task 6. It
builds with no project or source fixes beyond the settings `scripts/build_macos.sh` already passes:

```bash
xcodebuild -project tests/builds/osx/AudialSynthTests.xcodeproj -target "AudialSynthTests - ConsoleApp" \
  -configuration Release ARCHS=arm64 ONLY_ACTIVE_ARCH=YES GCC_TREAT_WARNINGS_AS_ERRORS=NO \
  GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NO_AUTH=1' \
  CODE_SIGN_IDENTITY=- CODE_SIGN_STYLE=Manual DEVELOPMENT_TEAM= PROVISIONING_PROFILE_SPECIFIER= \
  DEPLOYMENT_LOCATION=NO build
```

- Fix 1 (ad-hoc signing) and Fix 2 (`DEPLOYMENT_LOCATION=NO`) are needed here for the same reasons as
  the plugin/standalone projects, so `scripts/run_tests_macos.sh` carries both.
- Fix 3 (`JUCE_VST3_CAN_REPLACE_VST2=0`) is not needed: the console app has no VST3 wrapper. It is
  also already set in `plugin/JuceLibraryCode/AppConfig.h` (Task 4).
- The firebase-framework link fallback (`sed` on the tests `project.pbxproj`) was **not** needed:
  `grep -c firebase tests/builds/osx/AudialSynthTests.xcodeproj/project.pbxproj` is 0, and with
  `NO_AUTH=1` nothing references firebase.
- Warnings only, same families as the plugin build (`MACOSX_DEPLOYMENT_TARGET` 10.12 below the
  supported 10.13 floor, `-Wenum-enum-conversion` in `comb_filter.h`, `-Wnan-infinity-disabled` in
  JUCE `juce_CharacterFunctions.h`). No source file needed editing.

### Result

`tests/builds/osx/build/Release/AudialSynthTests` runs every registered test, the OpenGL interface
stress tests included, in about 3 minutes on this machine:

```
192 "Starting test:" lines, 192 "All tests completed successfully", 0 lines matching /fail/i
EXIT CODE: 0
```

`tests/main.cpp` has no printed summary - `getResult()` reports failures only through the process
exit status (0 = no failures, -1 = at least one). No pre-existing upstream test fails.

### Task 8 - `ResynthSection` compile adaptations

Two small changes to the task brief's code were needed to compile against JUCE 6.0.5. Neither
changes behaviour.

1. `Component::SafePointer::operator->` has a const overload that yields a `const ComponentType*`,
   and a non-`mutable` lambda captures its copy of the pointer as const, so `safe->setState(...)`
   and `safe->loadPreset(...)` inside the `MessageManager::callAsync` lambdas failed:

   ```
   src/interface/editor_sections/resynth_section.cpp:258:7: error: 'this' argument to member
   function 'setState' has type 'const ResynthSection', but function is not marked const
       safe->setState(state, message);
   src/interface/editor_sections/resynth_section.cpp:333:7: error: 'this' argument to member
   function 'loadPreset' has type 'const ResynthSection', but function is not marked const
       safe->loadPreset(preset);
   ```

   Fixed by calling through `safe.getComponent()->...`, which returns a non-const pointer
   (`getComponent()` is itself const). The same form is used in the `browseForSample()` callback.

2. `browseForSample()` originally used the modal `FileChooser::browseForFileToOpen()`. That is not a
   compile error, but it hangs the headless unit-test process: the "Full Interface / Stress Random
   Controls" test toggles every showing `ToggleButton` with `sendNotification`, which opens the
   RESYNTH overlay and then presses its Browse button, and the modal dialog never returns. Replaced
   with `FileChooser::launchAsync(...)` on a `std::unique_ptr<FileChooser> chooser_` member, reset in
   the destructor (destroying the chooser aborts a pending dialog). The 194-test suite then completes
   in about 3 minutes.

## 2026-09-17 - DSP fix

### DSP fix - 64-sample engine blocks to match Vital 1.6.4

One line, `src/synthesis/framework/common.h`:

```diff
--- a/src/synthesis/framework/common.h
+++ b/src/synthesis/framework/common.h
@@ -47,7 +47,7 @@ namespace vital {
   constexpr mono_float kPi = 3.1415926535897932384626433832795f;
   constexpr mono_float kSqrt2 = 1.414213562373095048801688724209698f;
   constexpr mono_float kEpsilon = 1e-16f;
-  constexpr int kMaxBufferSize = 128;
+  constexpr int kMaxBufferSize = 64; // Audial Synth: 64 matches Vital 1.6.4's engine block; 1.0.6 shipped 128, which quantises block-rate modulation differently (see docs/parity.md).
   constexpr int kMaxOversample = 8;
   constexpr int kDefaultSampleRate = 44100;
   constexpr mono_float kMinNyquistMult = 0.45351473923f;
```

Nothing else changed. It rebuilds clean with `scripts/build_macos.sh Release AudialSynth`
(three `** BUILD SUCCEEDED **`, same warning families as the 2026-09-16 baseline).

`src/common/synth_base.cpp` hardcodes a 64-sample block (`kBufferSize`) in its offline render
and preview paths, which now agrees with `kMaxBufferSize` by value rather than by reference;
keep them in sync if the constant ever changes.

#### Mechanism

`kMaxBufferSize` is the engine's processing chunk: each processor sees
`min(host_block, kMaxBufferSize)` samples per call, and control-rate inputs are read **once
per chunk**. Upstream Vital 1.0.6 uses 128; the proprietary 1.6.4 the presets were qualified
against uses 64.

That normally does not matter, because almost every block-rate value is smoothed or
interpolated across the chunk. The wavetable frame is the exception:
`SynthOscillator::setFourierWaveBuffers()` reads it once per chunk

```cpp
poly_float wave_frame = input(kWaveFrame)->at(0);   // synth_oscillator.cpp:808
```

and then truncates it to an integer frame index
(`utils::toInt(utils::clamp(wave_frame, 0.0f, kNumOscillatorWaveFrames - 1))`,
`synth_oscillator.cpp:849`). That truncation is a hard quantiser. Reading the same moving
signal 128 samples earlier instead of 64 shifts the sampled value by up to half a frame, and
whenever an integer boundary falls between the two read points the two builds load a
**different wavetable buffer** for that fade window. Each such mismatch corrupts exactly two
308-sample wavetable-fade windows (`kWavetableFadeTime * getSampleRate()`,
`synth_oscillator.cpp:47` and `:1398`), and the filters, compressor and meta-modulation
downstream turn that into whole-render divergence.

So the defect only appears when a modulation is routed to `osc_N_wave_frame` **and** the
frame is actually moving, which is exactly the corpus's bad family.

#### Probe evidence

Probe (`qualification/probe_wave_frame.py`, git-ignored): osc 1 only, unison 1,
`frame_spread 0`, no filters/compressor/FX, `oversampling 0`, 64-keyframe wavetable, one
modulation `env_2 -> osc_1_wave_frame`, 0.6 s render, harness defaults (1024-sample host
buffer - the fix is measured in the plugin, not worked around in the host).

| case | onset [0:1100] before | onset [0:1100] after | steady [1100:end] |
|---|---|---|---|
| modulated (`modulation_1_amount = 1`) | **-28.76 dB** | **-52.60 dB** | -51.91 dB (unchanged) |
| static control (`modulation_1_amount = 0`) | -51.95 dB | -51.95 dB | -51.93 dB |

Supporting measurements that identified the block size rather than a note-on state bug:

- With `env_2_delay` raised so the frame is **provably pinned** for the whole render, the
  onset was already at the floor (-51.95 dB) at every modulation amount. There is no
  voice-start transient - the divergence tracks frame *motion*.
- On a slow frame ramp, all 16 divergence regions started exactly on a 308-sample fade
  boundary and lasted exactly two windows (about 613 samples).
- A **constant** modulated frame matched at the floor at every value across five integer
  boundaries, so the value itself, rounding, and the crossfade shape are all identical.
- Each build's render is bit-identical across every host buffer size at or above its own
  block size and changes below it (1.6.4: invariant for >= 64; fork before the fix:
  invariant for >= 128). Feeding the **unfixed** fork 64-sample host buffers already
  reproduced the whole fix, which is what pinned the constant.

#### Verification

- `scripts/run_tests_macos.sh`: 195 tests started, 195 "All tests completed successfully",
  0 failures, about 5 minutes. No stress test's timing changed materially. (Note: the
  script's own `grep ... | head -20` truncates the console summary; the complete log is at
  `/tmp/audial_tests.log`.)
- Full parity, 207 presets, `qualification/parity/2026-09-17-block64`:
  median **-33.49 -> -57.77 dB**, worst **+0.86 -> -41.64 dB**, below -40 dB
  **83 -> 207 of 207**, largest regression across the corpus +0.01 dB. See `docs/parity.md`.

#### CPU cost

10 s of audio from `fe2d27b0302f7e42` (unison 16 on all three oscillators, filters, FX),
median of 5 runs after warm-up, via `qualification/cpu_cost.py`:

| build | s per rendered s | vs Vital 1.6.4 |
|---|---|---|
| fork, 128-sample blocks (before) | 0.0516 | 0.945x |
| fork, 64-sample blocks (after) | 0.0537 | **0.990x** |
| Vital 1.6.4 (reference) | 0.0543 | 1.0 |

**+4.1 %** CPU versus the old build, and still marginally faster than 1.6.4 itself.

## Task 11 - release build, packaging, and backend pin

- Added `scripts/package_macos.sh` (rebuilds Release, zips `AudialSynth.app`,
  `AudialSynth.vst3`, `AudialSynth.component`, `LICENSE`, and a `SOURCE.txt`
  pointing at the exact commit) and `docs/distribution.md`. `dist/` is
  ignored.
- `dist/AudialSynth-macOS-70b5016.zip` (9.2 MB), `unzip -l` confirms all five
  required entries: `AudialSynth.app/...`, `AudialSynth.vst3/...`,
  `AudialSynth.component/...`, `LICENSE`, `SOURCE.txt`.
- Re-ran `scripts/build_linux_vst3.sh` at this commit (the earlier Linux
  build in Task 4 was at `3372082`, before the `a262b49` engine-block fix).
  Both the `verify` and `artifact` Docker targets succeeded:

  ```
  #18 [verify 6/6] RUN python /verify_vst3.py ... || xvfb-run -a python /verify_vst3.py ...
  #18 2.304 rendered shape=(2, 66150) peak=0.3618
  AudialSynth.so
  ```

  Exported bundle: `docker/out/AudialSynth.vst3/Contents/x86_64-linux/AudialSynth.so`.

### PLUGIN_COMMIT

Tag `backend-v1` pins the render backend for the microservice
(`sound2vital-runpod` `PLUGIN_COMMIT`):

```
backend-v1 = cf2da9c822816af4fff1b2f48c825795b062d294
PLUGIN_COMMIT=cf2da9c822816af4fff1b2f48c825795b062d294
```

That is the last code commit of the final-review fix wave, which is what the
render backend is built from. The tag itself was then moved once more onto the
docs commit that records these literals, so `git rev-parse backend-v1` returns
that docs commit; the two trees differ only in `docs/`. Always confirm with
`git rev-parse backend-v1` before relying on the literal above.

### Pending user approval

No remote is configured and nothing was pushed. `docs/distribution.md`
documents `git push -u origin main --tags` as the next step once the user
confirms the GitHub URL used in `SOURCE.txt`
(`https://github.com/AudialAI/sound2vital-gui`).


## Vendored JUCE patch (2026-09-24)

`third_party/JUCE/modules/juce_gui_basics/native/juce_mac_NSViewComponentPeer.mm` carries an
`AUDIAL PATCH` block: support for *promised* files on the drag pasteboard
(`kPasteboardTypeFileURLPromise` via `NSFilePromiseReceiver`). Ableton Live drags clips out
of its own windows this way; stock JUCE 6.0.5 only reads `NSURL` objects and refuses the
drag. During the drag, placeholder names built from the promised UTIs are offered to
`isInterestedInFileDrag`; on drop the files are received into
`$TMPDIR/AudialSynth-drops/<stamp>/` and delivered through `handleDragDrop` once written.
Re-apply it if JUCE is ever upgraded. `FullInterface` is also a `FileDragAndDropTarget`
so a drop anywhere on the synth opens the Resynth panel.

## AUDIAL_ENV: the API base URL is baked in at build time (2026-09-16)

Users only ever enter an Audial user id and API key; the API base URL is no longer a text
field (`resynth_section.cpp` dropped that editor) or a stored config value
(`LoadSave::loadAudialCredentials()` ignores and deletes any stale `audial_base_url` key from
older configs). It comes from `AudialClient::kAudialApiBaseUrl`
(`src/common/audial_client.h`), which is `AUDIAL_API_BASE_URL` if that macro was defined at
compile time, else `https://api.audialmusic.ai`.

`scripts/build_macos.sh`, `scripts/run_tests_macos.sh` and `scripts/package_macos.sh` read the
`AUDIAL_ENV` environment variable (default `prod`) and select the macro accordingly:

| `AUDIAL_ENV` | Baked-in `AUDIAL_API_BASE_URL`                    | Use                                   |
|--------------|----------------------------------------------------|----------------------------------------|
| `prod`       | (unset; header default `https://api.audialmusic.ai`) | default, what gets shipped           |
| `dev`        | `https://starfish-app-2x28e.ondigitalocean.app`     | staging API                            |
| `mock`       | `http://localhost:8766`                             | `tools/mock_audial_api.py`, see docs/manual-checklist.md |

Example: `AUDIAL_ENV=dev bash scripts/build_macos.sh Release AudialSynth`. The macro is passed
through `GCC_PREPROCESSOR_DEFINITIONS`, e.g. (`dev`):

```
GCC_PREPROCESSOR_DEFINITIONS=$(inherited) NO_AUTH=1 JUCE_VST3_CAN_REPLACE_VST2=0 AUDIAL_API_BASE_URL=\"https://starfish-app-2x28e.ondigitalocean.app\"
```

The backslash-escaped quotes are required: `GCC_PREPROCESSOR_DEFINITIONS` is a
space-separated list of `-D` macros, and a string-valued macro needs its own quoting to
survive being turned into `-DAUDIAL_API_BASE_URL="https://..."` on the clang command line.
`scripts/package_macos.sh` forwards `AUDIAL_ENV` to `scripts/build_macos.sh` and names the zip
`AudialSynth-macOS-<sha>-<env>.zip` for anything but `prod` (which keeps the plain
`AudialSynth-macOS-<sha>.zip` name it always had).

`scripts/build_linux_vst3.sh` / `docker/Dockerfile.linux-vst3` need no `AUDIAL_ENV` handling:
the Linux VST3 build is the render-engine side and never talks to the Audial API.

## Sign in with Audial (2026-10-07)

The Resynth panel has a "Sign in with Audial" button, so nobody has to copy a user id and API
key from the website. It runs the OAuth device flow against the Audial API
(`AudialDeviceLogin` in `src/common/audial_client.h`): `POST /api/auth/device/code`, open
`verification_uri_complete` in the browser, poll `POST /api/auth/device/token` until the user
approves. Approval returns an API key named "Audial Synth on <computer>".

The sign-in is saved by `AudialSignIn` to `~/.audial/credentials.json` (mode 0600;
`%APPDATA%\Audial\credentials.json` on Windows). That file is shared with the text2vox
plugin, the `audial` command line and the Audial MCP server: signing in to any one signs in
all of them. It records the API that issued the key (`api_base_url`) and is ignored by a build
baked for a different `AUDIAL_ENV`. `AudialSignIn::inUse()` picks the credentials for a
request: the sign-in when there is one, otherwise the user id and API key typed into the
panel (`LoadSave::loadAudialCredentials()`, unchanged).

All of it lives in `audial_client.h/.cpp` and `resynth_section.h/.cpp`, which every exporter
already compiles, so no project file changed. Tests: `Audial Client` covers the response
parsing, the sign-in file (in a temp file, never the real one) and `inUse()`.

## The Windows build runs in CI (2026-10-12)

There is no local Windows machine, so `.github/workflows/windows-build.yml` *is* the Windows
build box. It runs on every push and on demand, and is the only way the Windows x64 binaries are
produced.

It runs on `windows-2022`, pinned deliberately: `windows-latest` has moved to the Windows Server
2025 + Visual Studio 2026 image, which no longer carries the `v143` toolset these projects are
configured for. When that image retires, bump the label and re-validate against the newer MSVC.

The build uses the hand-maintained Visual Studio exporters rather than CMake, matching how the
macOS build uses the checked-in Xcode projects:

- `plugin/builds/vs19/AudialSynth_SharedCode.vcxproj` then `AudialSynth_VST3.vcxproj`
- `standalone/builds/vs19/AudialSynth_App.vcxproj`

each built `Release|x64` with `/p:PlatformToolset=v143`. `SolutionDir` is passed as an msbuild
property per step, because the generated projects use it for `OutDir`, `IntDir` and the Shared
Code library path, and msbuild only sets it automatically when building a `.sln` rather than a
single `.vcxproj`. These projects are configured with `NO_AUTH=1` and without the firebase, IPP
and curl libraries upstream links, so no extra SDKs are needed on the runner.

Packaging mirrors `scripts/package_macos.sh`: `dist/AudialSynth-Windows/` gets the
`AudialSynth.vst3` bundle folder (the module goes in `Contents\x86_64-win\`, since JUCE links a
flat module on Windows), `AudialSynth.exe`, `LICENSE`, a `SOURCE.txt` pointing at the exact commit
as GPLv3 requires, and a Windows `README.txt`. That folder is zipped to
`dist/AudialSynth-Windows.zip` with an `AudialSynth-Windows.zip.sha256` in the same
`shasum -a 256` format as the macOS asset, and both are uploaded as the `AudialSynth-Windows`
workflow artifact.

### Re-running it for a tag

```bash
gh workflow run windows-build.yml --repo AudialAI/sound2vital-gui --ref main -f release_tag=v1.0.0
gh run watch "$(gh run list --repo AudialAI/sound2vital-gui --workflow windows-build.yml \
  --limit 1 --json databaseId -q '.[0].databaseId')" --repo AudialAI/sound2vital-gui --exit-status
gh release view v1.0.0 --repo AudialAI/sound2vital-gui --json assets
```

With `release_tag` set to an existing tag, the last step uploads the zip and the `.sha256` to that
release with `gh release upload --clobber`. The release lives in this same repo, so the built-in
`GITHUB_TOKEN` plus `permissions: contents: write` is enough - no extra secret. Leave
`release_tag` empty to only keep the artifacts.

### Two pluginval tests are scoped out, and why

The VST3 is validated with `pluginval --strictness-level 5`, but with two narrowing flags. Neither
hides a Windows problem; both were confirmed against the shipped macOS VST3 with the same
pluginval 1.0.4.

`--skip-gui-tests`: the editor asks for an OpenGL 3.2 context
(`FullInterface::setOpenGLVersionRequired` then `attachTo`). GitHub's headless Windows runners have
no GPU and expose only Microsoft's software OpenGL 1.1 rasterizer, so the context never becomes
current and pluginval's "Editor" test hangs until its 30s timeout instead of failing fast. The
editor is covered by the macOS build and by running the standalone.

`--disabled-tests "Basic bus"`: the "Restoring default layout" subsection of that group fails
with "Unable to restore default layout". `SynthPlugin` uses the bare `AudioProcessor()` constructor
with no `BusesProperties` and no `isBusesLayoutSupported` override, so the layout pluginval captures
as the default has the main output bus disabled (the test logs 0 in / 0 out), and the closing
`setBusesLayout()` of that captured layout returns `false`. This is upstream behaviour, not a
regression: running pluginval locally against `plugin/builds/osx/build/Release/AudialSynth.vst3`
fails exactly this one test too, and passes with `SUCCESS` once it is disabled. Giving the
processor a real declared stereo output bus would change how it negotiates channels with every
host, which is not a change worth making to turn CI green.

Everything else stays fatal at strictness 5: scan, cold and warm open, plugin info, programs,
parameters, audio processing across 3 sample rates x 5 block sizes, plugin state save/restore,
automation, automatable parameters, and the bus enable/disable tests.

To reproduce either locally on macOS:

```bash
curl -sLO https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_macOS.zip
unzip -oq pluginval_macOS.zip
./pluginval.app/Contents/MacOS/pluginval --strictness-level 5 --skip-gui-tests \
  --disabled-tests "Basic bus" \
  --validate plugin/builds/osx/build/Release/AudialSynth.vst3
```

Drop the `--disabled-tests` flag to watch it fail the one test, and drop `--skip-gui-tests` too if
you want the editor exercised (which works locally, where there is a real GPU).

One trap worth knowing: `--disabled-tests` takes the test names inline, comma separated. It only
treats the argument as a file of names when that argument is an **absolute** path
(`getDisabledTests` in pluginval's `CommandLine.cpp`); given a relative path it silently tokenises
the path itself as a test name, matches nothing, and disables nothing without warning. Inline names
are also what survives pluginval relaunching itself as a child process, because that relaunch
re-serialises the names as a comma-joined list rather than as a path.

### The exporter rename did not disturb the macOS build

The `vs19` projects were renamed and reconfigured from upstream's `Vial_*` targets to
`AudialSynth_*`. The Xcode projects are separate files, so `scripts/build_macos.sh Release
AudialSynth` was re-run afterwards to confirm: three `** BUILD SUCCEEDED **`, producing
`AudialSynth.vst3`, `AudialSynth.component`, `libAudialSynth.a` and `AudialSynth.app`.

## v1.0.1: the version define, the client header, and the warm-up status (2026-10-20)

### Which version is the Audial version

Two version numbers live in this fork and they are not the same number:

- `JUCE_APP_VERSION` (and `JucePlugin_Version*`) is the **Audial** release version, generated
  from the `version="..."` attribute of `plugin/vital.jucer`, `standalone/vital.jucer` and
  `tests/vital.jucer`. The .jucer files are the place to bump it, but Projucer is not run here,
  so the generated copies are edited to match by hand: `plugin/JuceLibraryCode/JucePluginDefines.h`,
  the `osx` Xcode projects plus their `Info-*.plist`
  (`CFBundleShortVersionString`/`CFBundleVersion`), the `vs19` `.vcxproj` files, and the
  `linux`/`linux_vst`/`linux_lv2` makefiles. `grep -rn "JUCE_APP_VERSION=" plugin standalone tests`
  should come back all one number.
- `ProjectInfo::versionString` in each `JuceLibraryCode/JuceHeader.h` stays on upstream Vital's
  **1.0.6**. It is written into every saved patch as `synth_version` and compared against when
  one is loaded (`LoadSave::compareVersionStrings`), so moving it to an Audial number would make
  this build claim preset-format ancestry it does not have. It is left alone deliberately.

`AudialClient::kClientVersion` is the first of the two (`AUDIAL_SYNTH_VERSION`, stringified from
`JUCE_APP_VERSION`), with a literal fallback for any build with no exporter define.

### Every API request names the plugin

`AudialClient::request()` prepends `AudialClient::clientHeaders()` to the per-request headers, so
`x-audial-client: audial-synth/<version>` and `User-Agent: audial-synth/<version> (JUCE)` go out
with the upload, the run call, the execution poll and the function-status probe. The API maps
`audial-synth` to its `resynth` client in the adoption figures; without the header it has to
guess from JUCE's default User-Agent.

`downloadToFile()` is deliberately left out: it fetches the finished preset from the storage URL
the API handed back, which is not an Audial API route.

### The warm-up status

`execution.warmup.state` is read out of the poll the panel already makes
(`/api/db/{user}/execution/{exe}`) and, while it says `initializing` or `working`, it owns the
status line through the one copy in `AudialClient::warmupMessage()` — the same sentences the
website pill, the SDK and the MCP server use. `cold` and `done`, an unknown state, and an
execution with no `warmup` object at all (a warm worker, or an API that predates the field) all
fall through to the old "Processing... N s of about M s" line, so nothing about a warm run
changes.

When the panel opens, and after signing in or out or saving an API key, it also fires one
`GET /api/functions/status?function=sound2vital` on a short-lived thread
(`ResynthSection::StatusProbe`) and shows a dot next to Browse: green "Ready" when the service is warm, amber "Warming up" when it is not. Everything about it is
best-effort — no credentials yet, a 404 from an API without the route, any other error, or a
body with no `warm` field leaves the readiness unknown, and unknown hides the dot rather than
guessing. The probe is cancellable and joined in the destructor like the render job, so closing
the window mid-request does not wait out the socket.

The route answers `{ "items": [{ "function", "warm", "queued", ... }] }`, with or without
`?function=` (the filter only shortens the list). `parseFunctionStatus()` reads that; v1.0.1 did
not, so its dot never showed. It also accepts the function's own object, a bare or
`{ functions: [...] }` list and a map keyed by function name, in case the route changes.
