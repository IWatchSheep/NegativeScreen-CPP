# NegativeScreen-CPP — Assignment 02A Review

**Review date:** 2026-12-23
**Repository:** `IWatchSheep/NegativeScreen-CPP`
**Prior review archive:** `CHATGPT_REVIEW.zip`, SHA-256 `4FA978927B23B373171996612B27374CD15E36B6F0F4F1EB53FF1937F13A0638`
**Outcome:** targeted display-controller and Windows-shell safety corrections are implemented. The pre-fix reproductions, sequential Debug/Release verification, and compatibility checks are captured under `review-evidence/`.

## Reproduced defects

The new fake-adapter regression tests were run before implementation changes. All five failed as expected; see `review-evidence/assignment02A-red.txt`:

- Disabling while the adapter had never been called submitted identity and overwrote external display state.
- Emergency recovery left `requested_enabled()` true.
- Timer setup failure left the active request true.
- A new activation was accepted after all identity-restoration attempts failed.
- Activation remained possible after shutdown restoration began.

## Corrections

`DisplayController::request(false, ...)` now cancels without submitting identity when this application has never touched the adapter. If timer creation fails before the first adapter call, emergency cancellation clears the request and leaves the external display alone. The regression also covers timer failure after an effect was applied, where identity restoration is required.

Emergency recovery clears the active request and all queued frames before attempting restoration. Selecting another effect after recovery only changes the selection; it cannot reactivate it because no active request remains. A new explicit enable is required. If identity restoration fails, the applied state remains unknown and `recovery_required()` is true. Further non-identity requests throw, pending frame application is blocked, and identity restoration can be retried. Successful restoration clears recovery-required state.

The tray menu now has **Restore Normal Colours**, and **Win+Alt+R** immediately submits identity even if the app has not previously touched the adapter. The required shortcut is registered before configurable shortcuts; registration failure produces an explicit error. Ordinary disable behavior remains non-invasive. On shutdown, the app sets its shutdown guard before restoration; the message handler ignores tray, hotkey, timer, HTTP, second-instance, and other activation messages during reentrant processing. Controller requests are also rejected once shutdown begins. Shutdown restoration and emergency retries report uncertain state rather than treating failure as success.

## Compatibility, licensing, and upstream baseline

The full `src/negative_screen.cpp`, public core header, `LICENSE`, and `LICENSE.txt` are SHA-256-identical to the corresponding files in the prior review archive; the exact hashes and comparison are in `review-evidence/assignment02A-builtins-compare.txt`. The `builtin_effects()` definition block is unchanged. Therefore all 20 built-in names, hotkeys, and 500 matrix coefficient positions remain unchanged. No numerical-core or license changes were made.

GPL-3.0-or-later licensing and Melvyn Laïly's original attribution remain intact. The exact upstream conversion baseline remains unknown: the port has no recorded conversion commit or source checksum. The previously documented upstream 2.6.1 release is not asserted as the conversion baseline.

## Verification

Windows / Visual Studio 18 multi-configuration / MSVC 19.52.37032 / Windows SDK 10.0.26100. The complete sequential command output is `review-evidence/assignment02A-final-build-test.txt`; the 22 fake-adapter/portable test-group results are in `review-evidence/assignment02A-test-groups.txt`.

| Check | Result |
|---|---|
| Debug configure/build, HTTP option off | Passed |
| Debug CTest, serial | 4/4 passed |
| Release configure/build, HTTP option off | Passed |
| Release CTest, serial | 4/4 passed |
| HTTP-enabled Windows Debug configure/build | Passed; compile only |
| Portable/fake-adapter test groups | 22 passed |
| Pre-fix Assignment 02A regressions | Five expected failures captured before changes |
| Built-in source and license compatibility | Exact source-file SHA-256 matches against prior archive |

## Limitations and actions not taken

No live display, GUI, or HTTP listener was run. The Windows hotkey-registration failure path and message-loop reentrancy are source-reviewed and compile-checked, not exercised against Windows interaction. If the Windows adapter persistently rejects identity, display state remains uncertain and activation is blocked; a later explicit restore or shutdown retry may recover it. No software was installed, no commit or push was made, and `vr_project` was not accessed.
