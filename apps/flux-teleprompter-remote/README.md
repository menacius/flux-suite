# Remote for Flux Broadcaster Teleprompter

Android remote (Android 8+) for the teleprompter of Flux Broadcaster, over the
local network: TCP 4457 for control, UDP 4458 to find the computer. Jetpack
Compose with Material 3; English and Greek.

In Flux Broadcaster, turn on Settings → Teleprompter → “Allow remote control on
the network” and type its 6-digit code in the app.

The protocol is the O-Prompter one, so this app started from O-Prompter's
remote. It reads the greeting line if there is one and never waits for it.

## Build

Needs JDK 17 and the Android SDK (platform 35).

    gradle :app:testDebugUnitTest :app:assembleRelease

The APK is `app/build/outputs/apk/release/app-release.apk`, signed with the
debug key: fine for side-loading, not for a store.
