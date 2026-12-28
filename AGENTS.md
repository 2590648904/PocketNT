# Rules for coding agents

- **Never use the Android emulator.** Test on a real phone, connected with `adb`. Do not install system images or make virtual devices, not even
  for an Android version that no connected phone has: say what could not be tested instead.
- **Leave the phone's settings as they are**, above all *Stay awake* in the developer options (`svc power stayon`, `stay_on_while_plugged_in`): its
  owner turned it on so that the phone does not lock during tests. Never enter or ask for its PIN.
