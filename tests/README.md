# Download integration tests

Build with `-DBUILD_TEST=ON` and run `ctest --test-dir build-release -C Release --output-on-failure`.

- `flowd-cli-test` is a GoogleTest suite that launches the CLI for argument validation, help/version output, unsupported protocols, file publication, and no-overwrite behavior.
- The CLI suite serves real HTTP on a local ephemeral port. It exercises both writers, range validation, fallback, validated checkpoint reuse, checkpoint commit failure, interrupt/hard-kill resume, lock contention, no-overwrite publication, and rejecting unsupported magnet links without creating files.
- The core API test checks structured errors for invalid inputs, unsupported protocols, cancellation, output conflicts and checkpoint operations.
- With `-DBUILD_GUI=ON`, `flowd-history-test` checks initialization, updates, and removal across database reopens.
- With `-DBUILD_GUI=ON`, the offscreen Qt test uses the original `MainWindow`, lists and new-download dialog. It checks the download workspace empty states, new-download entry point, and settings scrolling at minimum window size. It also checks live language and theme switching, including a simulated system appearance notification, and restoration of saved preferences. It also seeds completed and paused tasks through the history store, verifies removal without file deletion, pauses a live transfer, destroys and recreates the window and database connection, resumes only the missing range, then checks that completed tasks with the same URL and distinct destinations persist. In light and dark themes it also checks sidebar collapse, long filename elision without clipping card actions, and contrast of the rendered progress percentage and settings popup.

No public network is used by the tests. On Windows, CTest adds the configured Qt kit to the test process `PATH`. The GUI test requires the kit's `platforms/qoffscreen` and `sqldrivers/qsqlite` plugins; it does not require an install step.
