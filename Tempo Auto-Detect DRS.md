## Tempo Auto-Detect DRS

Use this content to create `tempo_autodetect_drs.md` in your workspace:

```markdown
# Tempo Auto-Detect Design Requirements Specification

**Target platform:** ESP32-class MCU (ES3C28P / ESP32-C family) with built-in board microphone only

## 1. Purpose & Scope

### 1.1 Objective

Design and implement a real-time tempo auto-detection system that analyzes live audio captured via the board's embedded microphone and outputs a stable, musically plausible user-facing tempo estimate in BPM for rhythmically regular music under real-world conditions.

### 1.2 Tempo Definition

Tempo means the BPM value a user would reasonably expect to tap along with at the musical beat level. The system shall prefer the musically perceived beat over subdivision pulses where possible.

The system shall explicitly manage ambiguity between:
- Beat tempo
- Half-time interpretation
- Double-time interpretation

### 1.3 Non-Goals

The system is not required to:
- Achieve perfect accuracy across all genres or recording conditions
- Produce a reliable estimate in under 1 second
- Reliably detect tempo for free-tempo, rubato, ambient, or weakly percussive music
- Perform machine learning inference, cloud processing, or large-model classification
- Separate multiple simultaneous musical sources
- Require an external microphone or add-on audio device

## 2. System Constraints

### 2.1 Hardware Constraints

- MCU: ESP32-class, ES3C28P SKU
- Clock: >= 120 MHz
- RAM: <= 400 KB usable SRAM
- No external RAM or storage assumed
- Audio input: onboard embedded microphone only
- Preferred capture path: built-in digital microphone interface if available
- Allowed degraded capture path: onboard analog microphone via ADC

### 2.2 Runtime Constraints

- Continuous real-time operation
- Average CPU utilization target: <= 40%
- Peak CPU utilization target: <= 60%
- No dynamic memory allocation during runtime
- No blocking calls in the real-time audio path

### 2.3 DSP Memory Budget

- All DSP buffers shall be statically allocated
- Total tempo-detection DSP memory budget: <= 64 KB
- Includes:
  - Audio frame buffers
  - Feature buffers
  - FFT buffers if used
  - Onset history
  - IOI history
  - Smoothing/state buffers

## 3. Supported Audio Conditions

### 3.1 Primary Supported Content

The system shall be optimized for music with steady pulse and clear transients, including:
- EDM / electronic
- Pop
- Hip-hop
- Drum-based rock

### 3.2 Degraded / Unsupported Content

Performance may degrade significantly for:
- Jazz, swing, rubato
- Classical and orchestral recordings
- Ambient or drone-based content
- Music with weak or absent percussive onsets
- Acoustic live ensembles with unstable timing
- Heavy environmental noise or speech-dominant scenes

### 3.3 Acoustic Assumptions

Validation and tuning shall assume:
- Near-field or room playback captured by the onboard microphone
- Moderate indoor background noise
- No extreme clipping or microphone saturation
- Microphone not mechanically coupled to strong vibration sources unless specifically designed for it

If conditions fall outside these assumptions, the system may suspend tempo lock rather than output an unstable estimate.

## 4. Output Behavior

### 4.1 Primary Output

The system shall output:
- Estimated BPM as integer
- Confidence as 0-100% or equivalent normalized score
- Detection state:
  - Searching
  - Candidate
  - Locked
  - No Tempo Detected

### 4.2 BPM Range

- Default valid BPM output range: 60-180 BPM
- Configurable range allowed if implementation requires tuning for other use cases
- The system shall not emit BPM outside the configured range

### 4.3 Update Rate

- BPM output shall update at no more than 1 Hz
- Confidence may update at the same rate or slower
- Locked BPM shall not jump rapidly between adjacent values without confidence justification

### 4.4 Uncertain Output Behavior

When confidence is low, the system shall either:
- Hold the last stable BPM and lower confidence, or
- Report no lock / no tempo detected

The system shall not output arbitrary or rapidly fluctuating BPM values during low-confidence periods.

## 5. Performance Requirements

### 5.1 Accuracy Targets

Under controlled conditions with known-BPM reference tracks:

| Music Type | Target Accuracy |
| --- | --- |
| EDM / electronic | +-1 to 2 BPM |
| Pop / hip-hop | +-2 to 3 BPM |
| Drum-based rock | +-3 to 5 BPM |

### 5.2 Latency Targets

- First candidate estimate available after >= 3 seconds of valid input
- Stable lock target: <= 8 seconds under supported material
- If no valid tempo is found within 10 seconds, system shall enter No Tempo Detected

### 5.3 Stability Targets

For supported material after lock:
- BPM shall remain within +-2 BPM for at least 90% of updates over a 30-second stable section
- Half-time / double-time misclassification rate shall be explicitly measured during validation
- False-lock rate shall be minimized in preference to faster acquisition

### 5.4 False-Lock Requirement

The system shall prefer staying in Searching or Candidate state over entering an unstable lock.  
A false lock is considered when:
- The estimate deviates from reference tempo by more than 10 BPM for at least 3 consecutive output updates, or
- The system oscillates repeatedly between half-time and double-time interpretations during a stable musical segment

## 6. Audio Capture Requirements

### 6.1 Sampling

- Sample rate: 8 kHz or 16 kHz
- Recommended default: 16 kHz
- Bit depth: >= 16-bit
- Mono only

### 6.2 Front-End Requirements

The input chain shall include or compensate for:
- DC offset removal
- High-pass filtering >= 20 Hz
- Low-pass filtering <= 3 kHz
- Clipping detection
- Optional noise floor estimation

### 6.3 AGC Handling

If automatic gain control exists anywhere in the capture path:
- It should be disabled where possible
- If it cannot be disabled, the DSP shall compensate for slow gain drift and reject fast gain pumping artifacts
- The system shall not treat gain-control transients as musical onsets

## 7. DSP Pipeline Requirements

### 7.1 Frame Processing

- Frame size: 256-1024 samples
- Overlap: 50-75%
- Processing shall be fully real-time
- Reference operating point shall declare one tuned configuration, for example:
  - 16 kHz sample rate
  - 512-sample frame
  - 75% overlap

### 7.2 Real-Time Budget

For the declared operating point:
- Worst-case DSP compute time shall not exceed available hop interval
- Preferred target: <= 50% of hop interval
- Firmware team shall verify timing on target hardware, not only in simulation

### 7.3 Feature Extraction

The system shall implement at least one beat-relevant onset feature and should preferably combine two or more complementary cues.  
Allowed features include:
- Short-time energy derivative
- Spectral flux
- Band-limited energy emphasizing approximately 40-200 Hz
- Envelope novelty or rectified onset strength

Preferred architecture:
- One transient-sensitive feature
- One periodicity-sensitive feature

### 7.4 Hybrid Tempo Evidence

The system should combine:
- Onset / inter-onset interval evidence
- Periodicity evidence such as autocorrelation, comb filtering, or histogram voting

A hybrid estimator is strongly preferred over onset-only estimation.

### 7.5 Onset Detection

The onset detector shall include:
- Adaptive thresholding
- Local peak-picking
- Minimum inter-onset interval
- Spurious onset rejection based on:
  - Minimum amplitude or salience
  - Minimum time separation
  - Optional spectral or band-energy consistency checks

### 7.6 Silence and Noise Handling

The DSP chain shall include:
- Silence detection
- Noise-floor estimation or adaptive gating
- Rejection of isolated sporadic transients
- Suspension of lock updates during silence or invalid signal conditions

## 8. Tempo Estimation Logic

### 8.1 IOI Analysis

- Maintain a rolling IOI buffer of at least 64 onset events
- Convert valid IOIs into BPM candidates
- Weight candidates by:
  - Recurrence
  - Temporal consistency
  - Agreement with recent history
  - Agreement with periodicity features if available

### 8.2 Candidate Filtering

The system shall:
- Reject candidates outside configured BPM range
- Merge near-duplicate candidates
- Score candidates by consistency over time
- Prefer candidates that remain stable over several update cycles

### 8.3 Half-Time / Double-Time Resolution

The system shall explicitly evaluate tempo relationships at:
- T
- T/2
- 2T

Resolution rules shall use a combination of:
- Candidate persistence
- Agreement with beat-spacing statistics
- Preference for common user-facing BPM ranges
- Prior locked state if confidence remains high

The system shall not resolve half/double ambiguity using a single-frame heuristic.

### 8.4 Musical Plausibility Bias

The estimator may bias toward musically common BPM clusters, but such bias shall be secondary to measured evidence.  
If bias is used, it shall be documented and bounded so it does not force an incorrect lock in unsupported material.

## 9. Temporal Smoothing and State Machine

### 9.1 Estimate Smoothing

The system shall smooth raw tempo candidates using one or more of:
- Median filtering
- Mode filtering
- Weighted vote over recent windows
- Hysteresis around current locked BPM

### 9.2 Rate Limiting

- BPM output shall not change by more than 5 BPM per second unless lock is explicitly broken and reacquired
- Large tempo changes shall require renewed evidence before being shown to the user

### 9.3 Detection States

The implementation shall include a state machine with at least:
- Searching
- Candidate
- Locked
- No Tempo Detected

Each state shall have clear entry and exit conditions.

## 10. Confidence and Lock Criteria

### 10.1 Confidence Definition

Confidence shall be derived from measurable internal agreement, not arbitrary scaling.  
It shall consider at minimum:
- Agreement among recent BPM candidates
- Agreement between IOI-based and periodicity-based estimates if both are used
- Duration of consistency
- Number and quality of valid onset events
- Signal validity and noise conditions

### 10.2 Lock Criteria

A BPM is considered Locked only when all of the following are true:
- At least 60% of recent BPM evidence agrees within +-2 BPM
- Agreement persists for at least 2 seconds
- Signal validity checks pass
- No competing half-time or double-time interpretation has similar score within a defined ambiguity margin

### 10.3 Lock Break Criteria

A lock shall be released if one or more of the following occur:
- Confidence drops below threshold for a configurable hold time
- A competing BPM interpretation consistently exceeds the current lock score
- Silence or invalid input persists beyond a configurable timeout

### 10.4 Low-Confidence Policy

When no candidate satisfies lock criteria:
- Maintain Searching or Candidate
- Optionally report last stable BPM with reduced confidence
- Do not present low-confidence guesses as locked tempo

## 11. User Interaction

The system should support:
- Single action to convert current BPM to half-time or double-time
- Manual BPM override
- Manual restart of detection
- Optional debug output of confidence and state

## 12. Resource Usage Requirements

### 12.1 CPU

- At the declared reference configuration:
  - Average DSP load target: <= 40%
  - Peak DSP load target: <= 60%
  - No frame deadline misses during continuous operation

### 12.2 Memory

- Static allocation only
- DSP memory <= 64 KB
- Stack usage shall be measured on target
- Implementation shall document memory consumed by:
  - Buffers
  - FFT workspace
  - State/history
  - Debug instrumentation if enabled

## 13. Robustness and Failure Modes

### 13.1 Required Failure Behavior

If no valid tempo is detected within 10 seconds:
- Output No Tempo Detected
- Do not emit random or weakly supported BPM values

### 13.2 Invalid Signal Conditions

The system shall detect and handle:
- Silence
- Clipping
- Excessive broadband noise
- Gain pumping artifacts
- Isolated non-musical impulses

During such conditions, the system shall pause or degrade confidence rather than forcing a lock.

### 13.3 Recovery Behavior

After invalid conditions end, the system shall:
- Resume candidate collection
- Rebuild confidence before relocking
- Avoid immediately reusing stale lock state unless evidence supports it

## 14. Validation and Test Requirements

### 14.1 Test Material

Validation shall include:
- Clean studio tracks with known BPM
- Speaker-to-microphone recordings
- Noisy room recordings
- Quiet intros followed by drums
- Tempo-dense material with half/double ambiguity
- Non-supported material to verify graceful failure

### 14.2 Required Metrics

The test program shall measure:
- Time to first candidate
- Time to lock
- BPM stability over 30 seconds
- Drift after quiet passages
- Half/double tempo error rate
- False-lock rate
- No-detection rate
- Recovery time after silence or noise burst

### 14.3 Pass/Fail Targets

At minimum, validation should demonstrate:
- Clean EDM/electronic: stable lock within 6 seconds on >= 90% of test tracks
- Pop/hip-hop: stable lock within 8 seconds on >= 80% of test tracks
- Supported material after lock: <= 10% of outputs outside +-2 BPM over 30-second steady sections
- Unsupported material: system should prefer No Tempo Detected or low confidence over false lock

### 14.4 On-Target Validation

All final timing, CPU, and memory claims shall be verified on actual target hardware, not solely in desktop simulation.

## 15. Design Philosophy

The system shall favor temporal stability, conservative lock behavior, and musical plausibility over fast but unstable estimates.

When evidence is weak or ambiguous, the system shall prefer delaying lock or reporting no tempo rather than presenting an incorrect BPM with high confidence.

## 16. Board-Specific Constraints

- Use only the ES3C28P board's embedded microphone hardware.
- Do not assume or require an external microphone.
- Confirm no runtime dynamic memory allocation in the entire real-time audio path.
- Prefer the built-in digital microphone interface if available; if analog input is the only option, use ADC capture with stronger signal validation and noise gating.
```

If you want, I can also produce a shorter one-page summary version.