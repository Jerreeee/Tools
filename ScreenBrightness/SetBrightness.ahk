#Requires AutoHotkey v2.0
#SingleInstance Force
; Pin the built-in laptop screen to a fixed brightness, re-apply it whenever
; Windows moves it, and keep a hotkey for the cases that slip through.
;
; Why a fixed level:
;   Windows adaptive brightness and battery-saver dimming keep nudging the panel
;   to levels that suit neither the room nor the eyes. This sets one value you
;   chose at login, restores it automatically after sleep or a change of power
;   source, and puts it back on Win+Alt+B any other time.
;
; How it works:
;   The display driver exposes WmiSetBrightness through the WMI class
;   WmiMonitorBrightnessMethods (namespace root\WMI). AutoHotkey talks to WMI
;   directly over COM via ComObjGet, so there is no PowerShell subprocess and no
;   console window flashing on the screen at login.
;
; Why the moniker has no leading "\\.\":
;   The usual form is "winmgmts:\\.\root\WMI", naming the local machine
;   explicitly. Omitting it defaults to the local machine anyway, and the short
;   form has no doubled backslashes to lose in transit — a mangled moniker fails
;   with the unhelpful 0x80041021 (invalid syntax) rather than anything readable.
;
; Scope and limits:
;   WMI only reaches the internal panel of a laptop. External monitors on
;   HDMI/DisplayPort are driven over DDC/CI instead, which this class cannot
;   touch, so they keep whatever brightness their own buttons set.
;
; Setup:
;   Requires AutoHotkey v2.0. A shortcut in shell:startup runs it at login; it
;   then stays in the tray to watch for power events and serve the hotkey.
;   Right-click the tray icon to exit.

BRIGHTNESS := 70   ; percent, 0-100
TIMEOUT := 1       ; seconds allowed for the panel to complete the change

; Windows power notifications. These three arrive on the script's hidden main
; window without any registration; the display-off/on notification does not, and
; would need RegisterPowerSettingNotification to hear about it.
WM_POWERBROADCAST := 0x218
PBT_APMRESUMESUSPEND := 0x07      ; resumed, user did something
PBT_APMPOWERSTATUSCHANGE := 0x0A  ; plugged in, unplugged, or battery saver flipped
PBT_APMRESUMEAUTOMATIC := 0x12    ; resumed on its own, e.g. a wake timer

; The panel is not ready the instant Windows says it has resumed, and Windows
; may apply its own brightness policy a moment after we do. So re-apply twice:
; once as soon as the driver is plausibly awake, once after the dust settles.
REAPPLY_DELAYS := [2000, 5000]    ; ms after the power event
reapplyPass := 0

; Apply at launch. A panel that cannot do this in software never will, so there
; is no point staying resident to watch for events we could not act on.
try {
    count := ApplyBrightness(BRIGHTNESS, TIMEOUT)
} catch as err {
    MsgBox "Could not set brightness via WMI.`n`n" ErrorText(err), "SetBrightness", "Icon!"
    ExitApp 1
}

if (count = 0) {
    MsgBox "No display reported WmiMonitorBrightnessMethods support.`n`n"
        . "This is expected on a desktop, or where only external monitors are "
        . "attached — those need DDC/CI, which WMI cannot reach.",
        "SetBrightness", "Icon!"
    ExitApp 1
}

OnMessage(WM_POWERBROADCAST, OnPowerBroadcast)
A_IconTip := "SetBrightness — " BRIGHTNESS "%, Win+Alt+B to re-apply"

; Re-apply on demand, for the drift that no power event announces — an idle
; screen blank, or Windows adjusting the panel for on-screen content.
; Change this line to move the hotkey: # is Win, ! is Alt, ^ is Ctrl, + is Shift.
; Avoid plain ^! combos on a Belgian AZERTY keyboard — that is AltGr, which
; KeyboardRemap already uses.
#!b:: {
    try {
        n := ApplyBrightness(BRIGHTNESS, TIMEOUT)
        TrayTip n ? "Brightness set to " BRIGHTNESS "%" : "No display supports WMI brightness",
            "SetBrightness"
    } catch as err {
        TrayTip ErrorText(err), "SetBrightness failed"
    }
}

; Windows wants a prompt return from this message, so do no WMI work here —
; just arm the timer and get out.
OnPowerBroadcast(wParam, lParam, msg, hwnd) {
    global reapplyPass, REAPPLY_DELAYS
    global PBT_APMRESUMESUSPEND, PBT_APMPOWERSTATUSCHANGE, PBT_APMRESUMEAUTOMATIC

    if (wParam = PBT_APMRESUMESUSPEND
        || wParam = PBT_APMPOWERSTATUSCHANGE
        || wParam = PBT_APMRESUMEAUTOMATIC) {
        ; Restart the sequence — a fresh event supersedes any pass still pending.
        reapplyPass := 0
        SetTimer(ReapplyAfterPower, -REAPPLY_DELAYS[1])
    }
    return true
}

; Runs once per delay in REAPPLY_DELAYS, rescheduling itself until the list runs
; out. Failures stay silent: a power event is not a moment to interrupt with a
; dialog, and the hotkey is there if it really did not take.
ReapplyAfterPower() {
    global BRIGHTNESS, TIMEOUT, reapplyPass, REAPPLY_DELAYS

    reapplyPass += 1
    try ApplyBrightness(BRIGHTNESS, TIMEOUT)

    if (reapplyPass < REAPPLY_DELAYS.Length)
        SetTimer(ReapplyAfterPower, -REAPPLY_DELAYS[reapplyPass + 1])
    else
        reapplyPass := 0
}

; Set every internal panel that supports software brightness control.
; Returns how many responded, so the caller can tell "worked" from "nothing to do".
ApplyBrightness(percent, timeout) {
    applied := 0
    wmi := ComObjGet("winmgmts:root\WMI")
    for monitor in wmi.ExecQuery("SELECT * FROM WmiMonitorBrightnessMethods") {
        monitor.WmiSetBrightness(timeout, percent)
        applied += 1
    }
    return applied
}

; COM failures often arrive with an empty Message and only an HRESULT in Extra,
; which displays as a blank error box. Fall back to whatever the object does have.
ErrorText(err) {
    if (err.Message != "")
        return err.Message
    if (err.HasProp("Extra") && err.Extra != "")
        return "HRESULT " err.Extra
    return "Unknown COM error (" Type(err) ")"
}
