# Incoming calls: handoff (work of 2026-11-29, written 2026-12-01)

## Resume here

- Branch `incoming-calls` in this repo. Everything is in the working tree, **uncommitted** (21 files changed, about 3,150 lines added, plus new `src/ringer.c`, `src/ringer.h` and this doc).
- `pio run -e esp32s3` builds clean (flash 67.9% used). `node --check twilio/voice.js` passes. The Function mock test passes.
- **Never run on hardware, never run against a real Twilio account.**
- Next step is the bench test (to-do T169). After a pass: README, version bump, release, Discord post.
- README.md is NOT updated yet. It still says the phone is outbound only and never registers.

## Why

Discord builders (kdcgarber, BlooLake, jordi) asked for incoming calls with a whitelist and a schedule (transcripts `discord-bot/transcripts/kid-phone/2026-11-06.md` and `2026-11-10.md`). The founder said on 2026-11-10 it would be added, with the whitelist enforced at Twilio. It was left out of the original guide on purpose so nobody following it blindly makes their kid reachable; hence off by default.

## Founder decisions

- Off by default.
- Per contact: a checkbox "Allow incoming calls from this number".
- A separate list of up to 8 other numbers that may call in but have no button.
- Only the blinking caller's button answers.
- Optional caller code: the caller types a 4 to 8 digit code on their keypad before the phone rings (founder's idea, against faked caller ID).
- Ringer is a bare two-wire toy speaker (from a Halloween toy).
- Working method: Opus subagents do the programming; the main chat manages and discusses.

## Decisions made by the assistant (founder can overrule, none confirmed yet)

- Caller code is optional. With none set, the setup page says caller ID can be faked. Open question: make it mandatory whenever incoming is on?
- A caller from the other-numbers list has no button, so all lights blink and any button answers.
- Bedtime refuses incoming calls. Contact available-hours do NOT apply to incoming calls.
- Bedtime also refuses while the clock is not synced yet (a power blip at night must not let calls through).
- The handset earpiece rings softly as well, so a phone with no speaker still rings.
- 1.5 s answer guard: presses right after answering are ignored, so a double press does not hang up.
- A full setup run points the Twilio number at the Function even with incoming off, so strangers are rejected instead of hearing Twilio's demo message.
- If the Twilio number already has someone else's voice URL, a TwiML app or a trunk, setup leaves it alone and shows a warning.
- Carrier-verified caller ID (STIR/SHAKEN, `StirVerstat`) is not required: it only exists for US and Canadian numbers and would block family abroad. The caller code covers the same risk.

## How it works

1. **Registration.** The phone REGISTERs `sip:<user>@<domain>` with its Twilio SIP domain on the same UDP socket it uses for calls, Expires 600, refresh at half the granted time, CRLF keepalive every 20 s while idle so the NAT hole stays open. Only when WiFi is up, the phone is provisioned and incoming is enabled. Unregisters when incoming is turned off.
2. **Twilio Function (`twilio/voice.js`).** A call to the Twilio number that is not from the SIP domain takes the inbound path. The caller must be valid E.164, not a withheld-ID stand-in, not the phone's own number, and in `INCOMING` or `INCOMING_EXTRA`; otherwise `<Reject>`. With `CALLER_CODE` set, a listed caller gets a `<Gather>` (three tries) before anything else. Then `<Dial><Sip>sip:SIP_USER@SIP_DOMAIN?X-Kidphone-From=...&X-Kidphone-Key=...</Sip>`, timeout 30 s, no `answerOnBridge`.
3. **Phone key.** `X-Kidphone-Key` is a 32-character per-device secret made at provisioning, stored in NVS and as the `PHONE_KEY` Function variable. The phone answers 403 to any INVITE without the right key, refuses all incoming with no key stored, and drops INVITEs while not registered. Reason: an independent review found that anyone who could reach the phone's public UDP port could forge an INVITE as a listed caller, bypassing Twilio.
4. **Phone-side checks.** Key, then the caller number (digits only) against contacts with `incoming` set and the extra list (403 if unknown), then `app_incoming_check()` in `main.c`: 486 at bedtime, clock unsynced with a bedtime scheduled, no handset, or a prompt, secret, test mode or emergency call in progress.
5. **Ringing.** 100, 180, state `CALL_INCOMING`. Speaker ringer (LEDC, 1000/1250 Hz warble, 2 s on / 4 s off), soft earpiece ring (`MODE_RING`), caller's light blinks fast (100 ms). 75 s local ring timeout answers 480.
6. **Answer.** 200 with SDP, retransmitted until ACK; RTP starts before the 200 so the NAT opens. Any button hangs up. The call length limit applies.
7. **What the caller hears when it does not connect** (English `<Say>`): "Nobody answered" on no answer; "can't take a call right now" on busy (bedtime and the other 486 cases); nothing on a decline from the setup page (603).

## New names

| Kind | Names |
|---|---|
| NVS keys | `c<i>_in`, `x0_name`/`x0_num` .. `x7_name`/`x7_num`, `ring_gpio`, `ring_vol`, `tw_in`, `phone_key`, `in_code` |
| Function variables | `INCOMING`, `INCOMING_EXTRA`, `SIP_USER`, `SIP_DOMAIN`, `PHONE_KEY`, `CALLER_CODE` (`none` stands for empty) |
| SIP headers | `X-Kidphone-From`, `X-Kidphone-Key` |
| Call state / audio mode | `CALL_INCOMING`, `MODE_RING` |
| `/api/status` | per contact `incoming`; `pins.ringer`; `settings.ring_volume`; `incoming` {`enabled`, `max_extra`, `extra`, `number_routed`, `program_ready`, `registered`, `reg_state`, `reg_code`, `reg_error`, `key_ready`, `code`, `code_min`, `code_max`}; `call.incoming` {`slot`, `name`, `ringing`}; `call.last.incoming`, `call.last.caller` |
| Save fields | `contacts[].incoming`, `incoming_extra`, `incoming_code` on `/api/contacts` and `/api/provision`; `ring_volume` on `/api/settings`; `ringer` on `/api/pins` |
| New endpoint | `POST /api/ringer/test` (3 s test ring) |
| Constants | `APP_TW_PROGRAM_VERSION` 5 to 6 (existing phones need "Run setup again" with the Auth Token) |

Two variables for the caller lists (not one) because 24 contacts plus 8 extras could pass Twilio's 450-character limit for a variable value. The restricted numbers key can already update these variables, so changing who may call in, or the caller code, needs no Auth Token. Only a full run sets the phone key, enables registration and routes the number.

## Speaker wiring (bench)

No speaker amplifier is in stock (the PCM5102A boards are line-level DACs). All parts below are in the parts tracker.

- 5V pin to speaker +.
- Speaker - through two 220 ohm resistors in parallel to the S8050 collector.
- S8050 emitter to GND.
- Ringer GPIO through 1k to the S8050 base.
- 10k from base to GND (keeps the speaker quiet while the pin floats during boot and flashing).
- 100 uF across 5V and GND near the speaker (ring pulses must not disturb the handset's USB power).

The series resistors protect the speaker if the pin ever sticks high. The ringer pin is picked on the setup page (Buttons and lights). For the published guide, a MAX98357A I2S amp is the likely better part (real audio, speakerphone later); not decided.

## Bench checklist

1. Flash the branch build over the COM port.
2. Setup page: "Run setup again", paste the Auth Token.
3. Tick "Allow incoming calls from this number" on your own contact, save.
4. Status card should say "Ready to receive calls".
5. Pick the ringer pin, press "Test ring".
6. Call the Twilio number from your phone. Your light blinks fast; press your button to answer. Check audio both ways, then hang up from each side.
7. Call from an unlisted number: rejected, phone silent.
8. Set a caller code, call again, try a wrong code three times.
9. Call during bedtime.
10. Place an outgoing call to confirm nothing regressed.

## What could fail on the bench

- **NAT.** If Twilio sends the INVITE from a different address than the registrar the phone registered with, a port-restricted home router drops it. Symptom: step 4 passes, step 6 never rings. Compare the INVITE's source IP in the serial log with the registrar address.
- **Second URI header.** Not confirmed that Twilio turns both `&`-joined URI parameters into SIP headers. Look for `X-Kidphone-Key: <redacted>` in the log; without it the phone answers 403.
- **Dial status mapping.** How Twilio reports the phone's 403, 486 and 603 to the Function has not been seen on a real call.
- **No-input on the caller code** relies on a `<Redirect>` after the `<Gather>`; only a real call proves it.
- **Stale binding.** After a local IP change the old registration lingers at Twilio up to 10 minutes; expected harmless.
- **Ringer sound.** Frequencies, earpiece level and the duty curve are first guesses.
- **Re-register on any config change** drops the registered flag for about one round trip; an INVITE in that window is dropped and Twilio's retransmission should be accepted.

## Review record

An independent read-only review of the SIP code found 12 items; all code items were fixed in a follow-up pass (forged INVITE, ringer silent after a live pin change, bedtime failing open before clock sync, command queue races with emergency calls and stale hangups, stale private Contact at Twilio, `learn_nat` overflow, oversize headers, config change lost during a REGISTER, truncated responses sent, wrong bedtime message). It found the UAS dialog handling, the outbound path after the refactor, parsing bounds, concurrency and the answer rule sound. The fixes themselves have not been re-reviewed.

Worth a look before committing: `src/setup_server.c` was briefly scrambled by a bad scripted edit during the caller-code pass and restored; it builds and the diff looked sane on a skim.

## After the bench passes

- README: Setup for parents, Hardware (ringer wiring), Configuration (NVS keys), Setup web page (API table), Twilio provisioning (registration mapping, number routing, new variables, phone key), Call flow, NAT (the phone now registers), Twilio side ("no registration needed" is no longer true), Buttons table, Privacy.
- `setup_server.h` header comment was already missing several endpoints before this work.
- Version bump, `web/manifest.json`, published bin, release notes, Discord post.
- Later ideas, not started: caller-facing lines in the phone's language (English only now), per-caller ring tones, spoken "Grandma is calling", MAX98357A for the guide, a separate "declined" result kind (a decline is recorded as missed).

## Function test

A mock of `Twilio.twiml` was used to test `voice.js` (listed caller, stranger, withheld, caller code tries, dial outcomes, outbound unchanged). It lives in a session scratch folder that may be cleared: `/private/tmp/claude-501/-Users-Shared-Documents-Muon-Decider/20afc256-25bd-4e5c-8c96-61d253eda1c6/scratchpad/voicetest/test.js`, run as `node test.js /Users/Shared/Documents/kid_phone/twilio/voice.js`. If it is gone, rebuild it; it is worth moving into `scripts/` when this is committed.

## Update 2026-12-03: ringer wired, first bench session

- **Ringer works** on the bench: toy speaker on GPIO 8, test ring from the setup page (`POST /api/ringer/test`) is audible.
- **Board swap.** The original bench board died during wiring (3V3 to GND reads 30 to 40 ohms after a meter probe slipped). The phone now runs on a second N16R8 board, flashed with this branch. It is a blank phone: WiFi saved, ringer pin 8 saved, **no Twilio setup, no contacts, handset not yet detected**. The old board's settings are gone.
- **Corrections to "Speaker wiring" above:**
  - The 5V header pin only outputs 5 V when the **IN-OUT** solder pad is bridged (it sits behind an input diode otherwise). The guide must say so, or take 5 V elsewhere.
  - Add the flyback diode across the speaker, band to 5 V (ringer.h already says this).
  - Bench used a 0.1 uF ceramic instead of the 100 uF; swap if the handset glitches during a ring.
  - The first S8050 measured as if its outer legs were mirrored (base 0.6 V, collector stuck at 3.1 V, gain about 3). A second S8050 worked. Tell builders to check with a battery before connecting to the board.
- **Battery test for the guide:** 3 AAA on the circuit's 5 V and GND wires, tap the GPIO wire on battery plus; a click per tap, collector under 0.3 V while held.
- **Flashing notes.** The five boards from the October order are N8R2 and cannot take this firmware (8 MB flash; the app is 11.3 MB). A board still on a pre-0.8.0 partition table needs bootloader + partition table + app, not the app alone. One board's auto-download did not work (DTR line): hold BOOT, tap RST, then flash with `--before no_reset`.
- **WiFi without the setup page:** Improv Serial over the COM port works (RPC "send WiFi settings").
- **Still owed:** handset on the new board (USB-OTG pad), first-time Twilio setup, then bench checklist steps 3 to 10. Nothing in the SIP path has been tested yet.

## Update 2026-12-03 (later): bench passed, released as 0.9.0

- Handset connected, first-time Twilio setup done on the new board, calls in and out work (founder's bench test, through one home router). An incoming call with no handset connected is refused with 486, as designed.
- Released as 0.9.0: README rewritten for incoming calls, installer image and manifest updated, guide blurb added. The Function mock test now lives at `scripts/test_voice.js` (`node scripts/test_voice.js`).
- Open after release (from the README pass, none blocking): the numbers key can read `PHONE_KEY` and `CALLER_CODE` (design decision); the incoming ring time is fixed at 30 s in `voice.js` and ignores the ring time setting; a config save re-registers, and an INVITE in that moment is dropped; `APP_RING_VOLUME_DEFAULT` lives in `config_store.h`, not `app_config.h`; the follow-up fixes from the review were never re-reviewed.
