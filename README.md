# ESP32 Tempo Auto-Detect

ESP-IDF project skeleton for ES3C28P onboard microphone tempo auto-detection.

## What is included

- `main/main.c`: application entry point and logging
- `main/audio_capture.c`: onboard microphone capture skeleton with overlapping frames
- `main/tempo_detector.c`: static-buffer tempo detection pipeline and state machine
- `Tempo Auto-Detect DRS.md`: design requirements specification for the ES3C28P board

## Build

1. Install ESP-IDF and set up the environment.
2. If needed, run `idf.py set-target esp32c3` or the appropriate target for your ES3C28P board.
3. Run `idf.py build`.
4. Flash the device with `idf.py -p <PORT> flash`.
5. Monitor output with `idf.py -p <PORT> monitor`.

The project includes a `sdkconfig.defaults` file so default configuration values are preloaded.

You can also use `./build.sh` to build the project and `./flash.sh <PORT>` to flash and monitor.

## Notes

- The implementation currently targets onboard ADC microphone capture.
- Configuration values are centralized in `main/config.h` and `main/board_config.h`.
- Update `main/board_config.h` for your ES3C28P board's microphone input path and ADC settings.
- Validation should include speaker-to-board tests and threshold tuning on the actual board.
- All runtime buffers are statically allocated to avoid dynamic heap usage in the audio path.
