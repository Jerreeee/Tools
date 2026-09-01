# ScreenBrightness

Pins the built-in laptop screen to a fixed brightness at login, so Windows adaptive brightness and battery-saver dimming stop moving it. Restores the level automatically after sleep or a power-source change, with a hotkey for the drift that slips through.

## `SetBrightness.ahk`

AutoHotkey v2.0 script. Sets the panel to `BRIGHTNESS` (currently 70%) at launch, then stays in the tray to watch for power events and serve the hotkey.

| | |
|---|---|
| **Auto re-apply** | After resume from sleep, and on plug/unplug or battery-saver flip |
| **Hotkey** | `Win+Alt+B` — re-apply on demand |
| **Autostart** | Shortcut at `shell:startup` → `SetBrightness.lnk` |
| **Exit** | Right-click the tray icon |

Change the level by editing one line at the top:

```ahk
BRIGHTNESS := 70   ; percent, 0-100
```

Change the hotkey by editing the `#!b::` line. `#` is Win, `!` is Alt, `^` is Ctrl, `+` is Shift.

**Do not use a plain `^!` (Ctrl+Alt) combo.** On a Belgian AZERTY keyboard that *is* AltGr, so it would collide with `KeyboardRemap/`, which binds AltGr combos. `Win+Alt` avoids the overlap. `Win+Alt+B` is also Xbox Game Bar's HDR toggle on some machines — it is free on this one, but that is the first thing to suspect if the hotkey ever stops responding.

## Autostart shortcut

The startup shortcut targets the AutoHotkey **executable** with the script as an argument, rather than pointing at the `.ahk` file:

```
Target:    C:\Program Files\AutoHotkey\v2\AutoHotkey64.exe
Arguments: "C:\Projects\Tools\ScreenBrightness\SetBrightness.ahk"
```

Pointing straight at the `.ahk` would depend on the file association, which installers and "open with" clicks quietly reassign.

Recreate it with:

```powershell
$w = New-Object -ComObject WScript.Shell
$s = $w.CreateShortcut((Join-Path ([Environment]::GetFolderPath('Startup')) 'SetBrightness.lnk'))
$s.TargetPath = 'C:\Program Files\AutoHotkey\v2\AutoHotkey64.exe'
$s.Arguments  = '"C:\Projects\Tools\ScreenBrightness\SetBrightness.ahk"'
$s.Save()
```

## How it works

The display driver exposes `WmiSetBrightness` on the WMI class `WmiMonitorBrightnessMethods` in namespace `root\WMI`. The script reaches it over COM with `ComObjGet`, so no PowerShell subprocess is spawned and no console window flashes at login.

`#SingleInstance Force` matters now that it is resident — re-running replaces the running copy instead of stacking a second tray icon.

### Automatic re-apply

`OnMessage(0x218, ...)` listens for `WM_POWERBROADCAST` on the script's hidden main window. Three `wParam` values trigger a re-apply, and all three arrive without any registration:

| wParam | Constant | Fires on |
|--------|----------|----------|
| `0x07` | `PBT_APMRESUMESUSPEND` | Resume, user-initiated |
| `0x0A` | `PBT_APMPOWERSTATUSCHANGE` | Plug in, unplug, battery-saver flip |
| `0x12` | `PBT_APMRESUMEAUTOMATIC` | Resume on a wake timer |

Two details that are easy to get wrong:

- **The handler does no WMI work.** Windows expects a prompt return from `WM_POWERBROADCAST`, so it only arms a timer. The COM call happens on the timer.
- **It re-applies twice, at 2s and 5s** (`REAPPLY_DELAYS`). One pass is not enough: the panel is not ready the instant Windows announces resume, and Windows may apply its own brightness policy a moment *after* we set ours. The second pass wins that race. A new power event resets the sequence rather than stacking onto it.

Failures during a power event stay silent — waking from sleep to a modal dialog would be worse than a screen at the wrong brightness, and the hotkey is the fallback.

### Two gotchas worth remembering

**The moniker is `winmgmts:root\WMI`, not `winmgmts:\\.\root\WMI`.** Both are valid, and the long form naming the local machine is the one most examples use — but its doubled backslashes are easy to lose when the script is written by a tool that eats escapes. A mangled moniker fails with `0x80041021`, which reports as an empty error message and points at nothing useful. The short form defaults to the local machine and has nothing to mangle.

**`ComObjGet` failures surface as a bare HRESULT.** `err.Message` is empty for these, so the number is all the diagnosis you get — hence the `ErrorText()` helper, which falls back to `err.Extra`. Worth decoding by hand:

| HRESULT | Meaning |
|---------|---------|
| `0x80041021` | Invalid syntax — usually a malformed moniker |
| `0x8004100E` | Invalid namespace — the path parsed but does not exist |

## Limits

**Internal panel only.** External monitors on HDMI/DisplayPort are driven over DDC/CI, which this WMI class cannot reach — they keep whatever their own buttons set. On a desktop, or with only external monitors attached, the script reports that no display supports the class and exits rather than sitting in the tray offering a hotkey that could never work.

**Idle screen blank is not covered.** Sleep and power-source changes announce themselves through `WM_POWERBROADCAST`; the display switching off on an idle timeout and coming back does not. That one needs `RegisterPowerSettingNotification` with `GUID_CONSOLE_DISPLAY_STATE`, a `DllCall` and a `POWERBROADCAST_SETTING` struct to unpack. Deliberately not done — the hotkey covers it, and in practice an idle blank usually restores the previous level anyway. Worth adding only if that turns out to be false on this machine.

## Diagnosing

Read the current level, and set one directly, without going through the script:

```powershell
# current brightness
(Get-CimInstance -Namespace root/WMI -ClassName WmiMonitorBrightness).CurrentBrightness

# set it (Timeout is in seconds)
$m = Get-CimInstance -Namespace root/WMI -ClassName WmiMonitorBrightnessMethods
Invoke-CimMethod -InputObject $m -MethodName WmiSetBrightness `
    -Arguments @{Timeout=[uint32]1; Brightness=[byte]70}
```

If `WmiMonitorBrightness` returns nothing at all, the panel does not support software brightness control and neither this script nor PowerShell will help.

**Testing the auto re-apply without actually sleeping the machine:** post the resume notification to the resident script yourself, then watch the level come back.

```ahk
DetectHiddenWindows true
SetTitleMatchMode 2
PostMessage 0x218, 0x12, 0, , "SetBrightness.ahk ahk_class AutoHotkey"
```

Dim the panel first, and give it past the 5s mark so both passes have run.

**Testing the hotkey from another script** needs `SendLevel 1` before the `Send`. AutoHotkey ignores its own synthetic input at the default level, so a plain `Send "#!b"` silently does nothing and looks like a broken hotkey.

**Launching AutoHotkey from a shell:** it is a GUI-subsystem program, so a plain launch returns immediately rather than waiting for the script — output appears seconds later and looks like a failure. Use `Start-Process -Wait` to get real timing and exit codes.
