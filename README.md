# kid_phone: a toddler phone that calls family over Twilio

- Build guide: https://muonsortes.com/toddler-phone
- Browser installer: https://allanbinder.github.io/kid-phone/
- License: Apache 2.0 (see LICENSE)

Toddler phone. An ESP32-S3 is USB host to a LIXADA retro telephone handset
(USB Audio Class, "AB17X USB Audio", VID:PID 001f:0b23) and a minimal SIP
client over WiFi to a Twilio SIP Domain in the parent's own Twilio account.
Pick up the handset, press a button, and the phone calls
that family member (G.711 mu-law, 8 kHz, RTP over UDP). Four buttons out of
the box (up to 24, on pins picked from the setup page), one per person, each
with an optional light that shows whether that person can be called right
now (optional availability schedule in their own time zone).

**Incoming calls** (optional, off by default, since 0.9.0): the parent picks
which numbers may call the phone. When one of them dials the Twilio number,
the phone rings (a small optional speaker, and softly in the handset), that
person's light blinks fast, and the child presses that button to answer.
Twilio turns everyone else away before the phone ever rings. An optional
code that callers type on their keypad guards against faked caller ID.

A button can also record a **secret message**: the child talks into the
handset and the phone emails the recording (a WAV file) to that button's
person, straight from the parent's own email account over SMTP. Either a
long press on a normal button, or a button that only records secrets.

A non-technical parent sets it up with no toolchain: flash from a browser,
type the WiFi name and password in the browser, then paste their Twilio
Account SID and Auth Token into a page served by the phone. The phone creates
everything it needs in their Twilio account by itself.

## Setup (for parents)

You need: a computer with Chrome or Edge, a Twilio account with one phone
number that can make calls (Console > Phone Numbers > Buy a number), and the
numbers of the people the phone should call (one is enough; four buttons
out of the box, more can be added, see Buttons and lights below).

1. Plug the phone's **COM** USB port into the computer. Open the installer
   page, press **Connect**, pick the port, choose **Install**.
2. When asked, type your WiFi name and password. The phone joins your WiFi.
   (More networks can be added later from the setup page, see below.)
3. Press **Visit device** (or open `http://kidphone.local/`). On that page,
   fill in who each button calls (name and number, `+1 555 123 4567` style;
   one person is enough), paste the **Account SID** and **Auth Token** from
   the Twilio Console home page, press **Connect**. Setup takes about a minute.
4. Press **Call ...**, or plug in the handset, pick it up, and press a button.

Later changes: names, which button calls whom, available times and phone
numbers are saved with **Save** and need no token. The Auth Token is used
once during setup and forgotten; the phone keeps a limited Twilio key that
can only update the list of numbers it may call (the Twilio Function only
dials numbers on that list), and updates it in a few seconds when a number
changes. If that key stops working (deleted in the Twilio Console, say), the
page asks for the Auth Token once and makes a new key.

**Only when they're available** (per person, optional): pick their time zone
and the times they are happy to take calls (presets "Weekday evenings",
"Weekend mornings", "Every day, daytime", or custom days and times, up to
four; a time like 22:00 to 01:00 runs past midnight). Outside those times
that person's light is off and their button says "They can't talk right
now" (then a short busy tone) instead of calling. Until the phone's clock has synced from the internet, everyone
counts as available (a clock problem never blocks a call).

**Secret messages** (optional, off until you set them up): the child tells
a secret into the handset and the phone emails the recording to someone, as
a sound file, from your own email account (nothing goes through Twilio or
any other server). Two parts on the setup page:

1. The **Secret messages** card: your email account. For Gmail:
   - turn on **2-Step Verification** at `myaccount.google.com/security`
     (Google only offers app passwords with it on);
   - open `myaccount.google.com/apppasswords`, type a name like "Kid Phone"
     and press **Create**;
   - on the card pick **Gmail**, type your Gmail address and paste the 16
     letter app password (spaces don't matter), then press **Save** and
     **Send test email**. The test goes to your own address; the card says
     "Test email sent" or why it failed (a refused login is almost always
     the app password).

   iCloud Mail and Yahoo Mail work the same way with their own app
   passwords (the card fills in their servers); for anything else pick
   **Other** and type the SMTP server, port and security (SSL/TLS on 465 or
   STARTTLS on 587). Some providers (possibly Outlook.com and Hotmail) may
   not allow app passwords for sending. The login must be a full email
   address; it is also the sender. The app password is never shown again:
   leave the box empty to keep it. The phone only uses the app password to
   send, but it is a mail password (it could also read mail), so treat it
   like one. It can't sign in to your account, and it can be removed on the same Google page at any time, which switches the
   phone's secrets off.

   Also on the card: your child's name (the subject reads "🤫 A secret from
   Mia, 7:42 pm", in the home time zone from the Bedtime card), the sender
   name, the longest secret (10 to 120 seconds, 60 by default), how many
   secrets an hour at most (5 by default; past it the button only plays the
   busy tone), and whether secrets are allowed at bedtime (off by default:
   then a secret press says "It's sleep time").

2. In **Who the phone calls**, each button has a **Secret messages**
   setting and the email address its secrets go to:
   - **Long press records a secret (a short press still calls)**: a normal
     contact button. A short press calls as before, but on the release
     instead of the press; holding it for 1.5 s starts a secret for that
     person instead.
   - **Secret button only**: the button never calls and needs no phone
     number (the phone does not even need Twilio for it). A press starts a
     secret. Its light is on whenever a press would record one.
   - **Off** (the default): the button works exactly as before.

What the child hears: "Tell your secret after the beep!", a beep, then the
phone records (the button's light blinks). A press of the same button ends
it; at the length limit a second beep ends it. Then "Shh! Your secret is on
its way." and the phone sends it in the background. Anything under 2
seconds is thrown away without a word (an accidental hold). One secret waits
to be sent at a time: until it has gone, another secret press plays the busy
tone. If the WiFi or the mail server is down the phone tries again (after
15 s, then doubling up to 16 minutes, 8 tries), never during a call; a
refused login gives up at once. A secret that has not gone yet is lost if
the phone loses power. The Status card shows the last secret ("Last secret:
sent 7:42 pm", or what went wrong).

**Call length**: calls end by themselves after 30 minutes (change it on the
setup page, 1 to 120 minutes). The phone hangs up and says "Time's up!";
pressing the button again calls back. After any call ends, presses are
ignored for 3 seconds, and while the phone is talking, so a child mashing
the buttons cannot place a burst of calls.

**Ring time**: the other phone rings for 30 seconds before the phone says
"They didn't answer the phone" (change it on the setup page, 10 to 60
seconds, since 0.8.2). Set it a little shorter than the callee's voicemail
delay so calls don't end up in voicemail. Needs the Twilio call program
from 0.8.2: press **Run setup again** once after updating.

**Emergency calls** (optional, off by default): on the setup page's
**Emergency calls** card, type a number of presses (15 to 20 works well;
5 to 50 allowed, empty = off) and press **Save**. Then pressing the same
button that many times in a row, each press less than 1.5 seconds after the
last, calls that person even at bedtime or outside their available times.
Just before the call the phone plays a short rising tune (four notes going
up, twice, about 1.4 s) that it plays for nothing else, so you can tell your
child: "If you really need me, keep pressing my button until you hear the
music." A longer pause, or a press of another button, starts the count
over. What the child hears on the way: the first press says why it cannot
call ("It's sleep time", "They can't talk right now") with the short busy
tone as usual; the presses after it are counted quietly, without the
sentence again. A person who is available is called on the first press, as
always. While emergency calls are on, a call a button has just made is not
hung up by more quick presses (the child was told to keep pressing): to hang
up, wait a moment, then press. It still needs WiFi and a phone that is set
up (otherwise the usual "isn't connected" or "isn't ready" sentence plays),
and a secret-only button never makes emergency calls. The card shows when it
was last used ("Last used: button 2 (Mom), 5 min ago", until the phone
restarts). The phone does not email anyone about it.

**Bedtime** (optional, off by default): on the setup page's **Bedtime**
card, turn on "Put the phone to sleep at night" and set when the lights go
off and come back on (say 19:30 to 07:00; a window that ends earlier than
it starts runs into the next morning). Pick the **home time zone**, where
the phone is (it starts on your computer's own zone). During bedtime every
contact light is off, even for people who are available, and pressing a
button says "It's sleep time. You can call in the morning." (then a short
busy tone) instead of calling. At the end time the lights come back on by
themselves, each following that person's own times as usual. A call that
is already going when bedtime starts is not cut off (the call length limit
still ends it), and the **Call** buttons on the setup page keep working, so
you can still test. Until the phone's clock has synced, bedtime is not
applied to presses (incoming calls are refused then instead, see Incoming
calls). During bedtime the phone does not ring for incoming calls. The card
shows what is happening now, for example "Asleep now, lights back on at
07:00" or "Lights go off at 19:30". Changing bedtime
never needs the Auth Token.

If a person is in another country, turn that country on in the Twilio
Console under Voice > Settings > Geo permissions. The phone does not change
that setting.

**Incoming calls** (optional, off by default, since 0.9.0): nobody can call
the phone until you say who may. In **Who the phone calls**:

- Tick **Allow incoming calls from this number** under each person who may
  call the phone. That person's button then also answers their calls.
- **Other people who may call (no button)**: up to 8 more names and numbers
  (`+1 555 123 4567` style) that may call the phone but have no button of
  their own. When one of them calls, all the lights blink and any button
  answers. They can't be called from the phone.
- **Code callers must type (optional)**: 4 to 8 digits. With a code, the
  person calling hears "Please type your code for the kid phone." and must
  type it on their keypad before the phone rings; three wrong tries and the
  call ends. Caller ID can be faked, so without a code someone who knows a
  family member's number could pretend to be them and make the phone ring.
  Give the code to the people on the list. The page shows the saved code so
  you can read it again.

Press **Save**. Like a changed number, this goes to Twilio in a few seconds
and needs no Auth Token (the phone's limited key covers it). The Status card
then has an **Incoming calls** row: "Ready to receive calls" when it works
(with "(callers type a code first)" when a code is set), "Connecting to
Twilio..." for a moment after a change, "Off" while nobody is ticked, or
what to do (usually **Run setup again** once).

When an allowed person calls your Twilio number:

- The phone rings: the ringer speaker if you fitted one (see Hardware), and
  always a soft ring in the handset, so a phone with no speaker still rings.
  The ring is a warble, 2 seconds on and 4 off. That person's light blinks
  fast and the other lights go dark (all of them blink for someone with no
  button). The board light flashes white.
- Your child presses the blinking button to answer (any button for someone
  with no button; the other buttons do nothing while it rings). Presses in
  the first 1.5 seconds after answering are ignored, so a double press
  doesn't hang up the call just picked up. After that, any button hangs up,
  as in an outgoing call. The call length limit applies to these calls too.
- It rings for about 30 seconds. If nobody answers, the caller hears "Nobody
  answered the kid phone. Please try again later." and the setup page shows
  "Missed call from (name)."
- On the setup page, the **Try it** card shows who is calling, and its
  **Hang up** button becomes **Decline**: the call ends and the caller hears
  nothing more.

The phone does not ring, and the caller hears "The kid phone can't take a
call right now. Please try again later.", during bedtime (also when a
bedtime is set but the phone's clock has not synced yet, say after a power
cut at night), when no handset is plugged in, when the phone is already in
a call, and while it is speaking, recording a secret, in a test mode or
starting an emergency call. A person's available times (above) only limit
calls from the phone; they do not stop that person calling in. Calls from
numbers that are not on the list, and from callers who hide their number,
are turned away by Twilio without being answered, and the phone never
knows. The caller only hears English sentences for now, whatever the
phone's voice language.

For incoming calls to reach the phone, setup points your Twilio number at
the phone's call program. If that number already answers calls for
something else (your own voice URL, a TwiML app or a SIP trunk), setup
leaves it alone and says so in the setup log, and the Status card says
incoming calls are not set up.

**Updating to 0.9.0**: incoming calls need the new Twilio call program. On
a phone set up with older software, press **Run setup again** once and
paste the Auth Token (the Status card says so until you do). Until then the
phone works as before and cannot take calls. 0.9.0 is also the first
installer release with the **Ring time** setting from 0.8.2.

**More than one WiFi network**: the phone remembers up to 5 WiFi networks
(for example home, grandma's house, a phone hotspot). On the setup page,
the **WiFi networks** card lists them and shows which one the phone is on
and how strong its signal is. **Scan for networks** lists what the phone can
see nearby (name, signal bars, secured or open; the phone uses 2.4 GHz WiFi
only); tap one, or type a name for a hidden network, enter the password
(8 to 63 characters, empty for an open network) and press **Add**. Adding a
network does not move the phone off the one it is on: the new one is used
the next time the phone connects. Adding a name that is already saved
changes its password. **Remove** forgets a network; removing the one the
phone is on right now asks you to confirm (the phone then switches to the
strongest other saved network), and the last saved network cannot be
removed (the phone could never get back on WiFi; use a factory reset to
start over). Passwords are never shown again, not even on the setup page.

At power-on and whenever the WiFi drops, the phone looks at all the
networks around it and joins the strongest saved one it can see (with mesh
WiFi or extenders, the strongest access point of that network). If that
fails (wrong password, say) it tries the next one. If none works it tries
again after 10 seconds, then 20, 40 and every 60 seconds, forever. Once it
is on a network that works it stays there, even if another saved network
is stronger: it only switches after a disconnect.

**Why is it on that network?** The phone keeps a short connection history
in memory (cleared when it restarts), so no computer cable is needed. Under
each saved network the WiFi card shows one line: the last try if it failed
("Last try: wrong password (5 min ago)") or how strong the last scan saw it
("Last seen -66 dBm"). A wrong password is shown in orange with what to do:
press **Remove**, then add the network again with the right password
(passwords are case sensitive). **Recent connection attempts** (collapsed,
under the list) shows the last 8 attempts, newest first: network, result
(connected, wrong password, network not found, no answer from the router,
joined but no IP address from the router, connection dropped, or the
driver's reason in words), the signal the phone saw just before, and how
long ago. The **WiFi settings** link next to the WiFi line at the top of
the page jumps to this card.

**Taking the phone to another house**: add that house's WiFi on the setup
page **before** you leave, while the phone is still on your WiFi (you need
its name and password). At the other house the phone joins it by itself.
If you forgot: plug the phone's COM port into a computer there, open the
installer page, press **Connect**, and use the WiFi setup (Improv) to add the
network; the networks already saved are kept. As a last resort, hold BOOT
for 10 s (factory reset) and set the phone up from step 1.

**Handset troubleshooting** (setup page, **Advanced**): for a handset that
plugs in but stays silent. It shows the handset's name, USB ID and the
earpiece and mic formats the phone chose. **Play a test tone** sends a 3 s
1 kHz tone to the earpiece (idle only). The options below it are saved and
applied when the phone restarts (**Save and restart**): a USB buffer layout
(Standard, or a bigger earpiece buffer at the mic's expense), a speaker only
test (the mic is not opened, so calls are one way), leaving the earpiece
volume as the handset sets it, and a detailed USB log for the installer
page's **Logs & Console**. Leave them on Standard and unticked unless
troubleshooting. A factory reset clears them.

**Starting over (factory reset)**: on the setup page open **Advanced**, type
`RESET` and press **Factory reset**. Or hold the **BOOT** button on the
phone's board for 10 seconds (the light blinks amber from 1.5 s on; let go
before 10 s to cancel). Either way the phone forgets everything (all saved
WiFi networks, Twilio connection, people, times, call length, emergency calls, bedtime, secret message email, incoming calls and the ringer) and restarts ready for step 1
above. Nothing in your Twilio account is deleted. The contact buttons cannot
reset the phone: holding them does nothing.

The earpiece is **silent while the phone is idle**, whatever its state:
there is no hook switch yet, so a handset lying on the table would otherwise
play a tone all day. The lights are the "on" indicator. The phone only makes
a sound in answer to a press (the call itself, a spoken sentence explaining
why it cannot call, and a short busy tone after a failed call or a refused
press) or when an allowed person calls it (the ring). Then it is silent again. (`APP_IDLE_DIAL_TONE 1` in
`src/app_config.h` brings back the old idle tones: dial tone when ready, a
slow beep with no WiFi, fast busy when not set up.)

What the lights and the earpiece tell you:

| Contact lights | Board light | Earpiece | Meaning |
|---|---|---|---|
| all off | red blinking | silent | no WiFi (a press says "The phone isn't connected") |
| all off | blue | silent | WiFi OK, Twilio not set up yet (a press says "This phone isn't ready yet") |
| on for whoever can be called | green | silent | ready, press a lit button to call |
| a secret button's light on | | silent | a press records a secret (email set up, WiFi, nothing waiting to be sent, under the hourly limit) |
| that button's light blinks | | prompt, beep, then silence | recording a secret |
| off for one person | green | silent | that slot is empty, or the person is outside their available hours |
| all off | green | silent | bedtime (a press says "It's sleep time") |
| | blue pulsing | silent | Twilio setup running |
| that person's light blinks | white pulsing | ringback, then the call | in a call |
| the caller's light blinks fast, the others off (all blink fast for someone with no button) | white flashes | soft warble, 2 s on / 4 s off (and the ringer speaker, if fitted) | an allowed person is calling the phone: press the blinking button to answer |
| | | spoken sentence, then busy (480 + 620 Hz, 500 ms on/off) for 5 s | the last call failed |
| | | spoken sentence, then busy for 2.5 s | bedtime, the button pressed has nobody set up, or the person is outside their available hours |
| | | four rising notes, twice, then ringback | emergency calls: the button was pressed enough times in a row, the phone is calling past bedtime or their hours |
| | amber fast blink | | BOOT button held: keep holding for 10 s to erase everything, let go to cancel |

No lights at all means the phone is not working (no WiFi, not set up, no
power) or nobody can be called right now; pressing a button then explains
which with a spoken sentence.

What the phone says (it speaks instead of only beeping, then goes silent
again):

| What the phone says | What it means | What to do |
|---|---|---|
| "Time's up! Press the button again to call again." | The call reached the call length limit and the phone hung up. | Nothing. Raise the limit on the setup page if calls should last longer. |
| "They can't talk right now. Try again later." | That person is outside the available times set for them. | Nothing, or change their times on the setup page. |
| "They didn't answer the phone." | The person did not pick up within the ring time (30 s unless changed on the setup page), or declined the call (Twilio says it, then about 4 s of quiet, then hangs up). The phone says the same words itself if Twilio rejects the call as busy, declined or not answered (SIP 480, 486, 600, 603), or it rang for 90 s with no answer. | Nothing. |
| "The phone isn't connected. Ask a grown-up for help." | No WiFi, or WiFi without internet (the phone could not look up or reach Twilio), or the WiFi dropped during a call. | Check the router and internet. A red blinking board light means no WiFi at all: none of the saved networks is in range or accepts the saved password (a new house, a new router, a changed password). Add the network from the setup page, or from the installer page (see "Taking the phone to another house"). |
| "It's sleep time. You can call in the morning." | Bedtime is on and it is inside the bedtime hours (home time). | Nothing, or change bedtime on the setup page. |
| "This phone isn't ready yet. Ask a grown-up for help." | Twilio setup has not been done, or the button pressed has nobody set up, or (a secret press) the email account for secret messages is not set up. | Open `http://kidphone.local/`, finish setup or fill in that button, or the Secret messages card. |
| "Tell your secret after the beep!" | A secret message is starting (a long press or a secret button). | Nothing. Talk after the beep; press the same button to finish. |
| "Shh! Your secret is on its way." | The secret is recorded and queued; the phone emails it in the background. | Nothing. The Status card shows when it has gone, or why it has not. |
| "Oops, that call didn't work. Let's get a grown-up to help." | Twilio refused the call: login rejected (401/403/407, run setup again), SIP domain gone (404), the call was cut off by Twilio within 5 s (usually Geo permissions for that country, or a trial account calling an unverified number), or any other error (credit, account suspended). | Open the setup page: **Try it** shows the detailed reason of the last call. Then fix it in the Twilio Console or press **Run setup again**. |

Note on calls that ring out: Twilio answers the phone's call at once and
plays the ringing itself (see Twilio side below), so the phone cannot tell
an unanswered call from a normal one. The Twilio Function therefore says
"They didn't answer the phone." on the call itself, in the same voice as
the phone, before it hangs up. Its quiet tail keeps that call longer than
5 s, so the phone does not take it for a Twilio block. "Sorry, this phone
can't call that number." (Twilio's own voice) only plays if the number is
not on Twilio's list for this phone, which means the phone and Twilio are
out of step: press **Save** on the setup page, or **Run setup again**.

After a firmware update the Status box may say the Twilio account still
has the call program from older phone software. Press **Run setup again**
once (it needs the Auth Token); changing numbers alone does not update it.

**Voice language** (since 0.7.0): the setup page's **Voice language** card
picks English (the default), Catalan (Català), Spanish (Español), French
(Français), Italian (Italiano), Dutch (Nederlands), German (Deutsch),
Vietnamese (Tiếng Việt) or Brazilian Portuguese (Português) for every
sentence in the table above. **Save** applies it at once, no token needed;
**Play a sample** says "They didn't answer the phone." on the handset in the
saved language (handset plugged in, phone idle). The phone tells Twilio its
language on every call, so Twilio's own no-answer sentence follows a change
right away too, once the account has the call program for that language
(**Run setup again** once after updating: from 0.6.x or older for Catalan
and Spanish, from 0.7.x or older for the 0.8.0 languages; until then Twilio
says it in English).

Contact lights: on = can be called now, off = not set up, outside their
hours, bedtime (all off), or the phone itself cannot call (no WiFi or Twilio
not set up; then all are off), blinking = being called (or talking after
calling the phone) or recording a secret, blinking fast = that person is
calling the phone (press it to answer). A secret button's light is on when a press would record a secret.

## Hardware

- Board: ESP32-S3-DevKitC-1 clone, module N16R8 (16 MB flash, 8 MB octal
  PSRAM; GPIO 33-37 belong to the PSRAM and are not used).
- **COM port** (USB-UART bridge, UART0 on GPIO 43/44): flashing, console,
  logs. Connect this one to the Mac.
- **Native USB port** (GPIO 19/20, labelled USB or OTG): USB host. Plug the
  handset in here.
- **USB-OTG solder pad bridged**: required, so the board's 5 V comes out of
  the native port and powers the handset. On this clone (YD-ESP32-S3 layout)
  there are two pads near the USB-C jacks: **USB-OTG** joins the native jack's
  VBUS to the 5 V rail (this is the one that matters), **IN-OUT** bypasses the
  diode on the 5V header pin (does nothing for the handset, but the optional
  ringer speaker below needs it: without it the 5V pin is input only). With
  USB-OTG bridged, never plug the native port into a computer (it would
  back-feed 5 V), and do not feed a second supply into the 5V header pin.
- Symptom of a missing bridge: `HPRT ... conn=0 ... D+=0 D-=0` and no USB
  activity at all, even though the handset works on a computer.
- **Buttons and lights**: picked on the setup page (**Buttons and lights**
  card), saved in NVS (`pins`), applied as soon as you press Save (no
  restart). Each button is a contact slot: button i calls the person in slot
  i, and its light (optional) shows whether they can be called right now. A
  button with no light calls normally; it just has no availability or
  bedtime light. With nothing saved (every phone set up before 0.5.0, and
  after a factory reset) the phone uses the original wiring:

  | Person | Button (other lead to GND) | Light (GPIO -> 330 ohm -> LED -> GND) |
  |---|---|---|
  | 1 | GPIO 4 | GPIO 15 |
  | 2 | GPIO 5 | GPIO 16 |
  | 3 | GPIO 6 | GPIO 17 |
  | 4 | GPIO 7 | GPIO 18 |

  Wire as many as you have people; one is fine, unwired buttons never fire
  (internal pull-up) and unwired lights do nothing. These eight pins sit in
  one run on the DevKitC's left header.

  Pins the page offers (`APP_ASSIGNABLE_GPIOS` in `src/app_config.h`, 24 in
  all, every one broken out on this board): **1, 2, 4-18, 21, 38-42, 47**.
  Left out: strapping pins (0, 3, 45, 46; 0 is the BOOT button), native USB
  (19/20, the handset), UART0 (43/44, console and Improv), flash (26-32),
  octal PSRAM (33-37) and the RGB LED (48). 39-42 are the pad JTAG pins, but
  JTAG on this build goes over USB (eFuse default) and nothing uses them, so
  they are plain GPIOs. 15/16 are the optional 32 kHz crystal pins, unused on
  this board.

  Every pin is used once, so a button and a light each take one. With 12
  buttons or fewer every button can have a light; past that the page warns
  how many buttons will have to go without (24 buttons = no lights at all).
  Each new button the page adds comes with a light while there are pins to
  spare. The page only offers pins that are still free, and the phone
  refuses a duplicate or a pin outside the list. A button can only be
  removed (the last one in the list) once its person's number is cleared and
  saved, so Twilio's list never holds a number no button can call.

  Buttons need no resistor (internal pull-up, 30 ms software debounce).
  Lights are active high: GPIO to a 330 ohm resistor to the LED's long leg
  (anode), short leg to GND. For a solderless build use LED modules with a
  built-in resistor (signal to the GPIO, minus to GND).
- **Ringer speaker** (optional, for incoming calls, since 0.9.0): a small
  bare speaker (about 8 ohm, the kind in a toy) switched by an NPN
  transistor. Never put the speaker straight on a GPIO. Wiring, as tested
  on the bench:

  - Speaker + to the board's **5V** pin. On the guide's board (YD-ESP32-S3
    layout) that pin only puts out 5 V when the **IN-OUT** solder pad is
    bridged; without it the speaker stays silent. With it bridged, never
    feed a second supply into that pin.
  - Speaker - through two 220 ohm resistors in parallel (about 110 ohm) to
    the collector of an S8050 NPN transistor; emitter to GND.
  - Ringer GPIO through 1k to the base, and 10k from the base to GND (keeps
    the speaker quiet while the pin floats during boot and flashing).
  - A small diode (1N4148 or 1N400x) across the speaker, band toward 5 V.
  - 100 uF across 5 V and GND near the speaker.

  Clone S8050s can have collector and emitter swapped compared with the
  datasheet. Test the circuit off the board first with 3 AAA cells: pack +
  to the circuit's 5 V wire, pack - to its GND wire, then tap the GPIO wire
  on pack +. Each tap should click, and the collector should read under
  0.3 V while it is held. If it does not click, turn the transistor around.

  It is quiet on purpose (the series resistors protect the speaker if the
  pin ever sticks high), and the handset earpiece rings softly as well, so
  the speaker is optional. Pick its pin on the setup page under **Buttons
  and lights** (**Ringer**, same pool of pins, never one a button or light
  uses; applied live). The **Ringer** card sets the loudness (0 to 100, 60
  by default, through the duty cycle of the square wave) and has a **Test
  ring** button (3 s at the saved volume). The pin is held low whenever the
  ringer is silent, so no DC flows through the speaker.
- **BOOT button** (on the board, GPIO 0, active low, on-board pull-up): the
  parent-only button for test modes and factory reset (see Buttons). GPIO 0
  is a strapping pin, so the firmware only reads it after boot and never
  drives it. Holding it while the board resets still starts the ROM
  downloader, as for flashing.

## Build, flash, monitor

Pure ESP-IDF 5.5 via PlatformIO (`espressif32@6.13.0`, `framework = espidf`).
The UAC class driver `espressif/usb_host_uac` (1.5.x) is pulled from the ESP
component registry through `src/idf_component.yml` on the first build.

Use the PlatformIO in `~/.platformio/penv` (Python 3.13). The Homebrew `pio`
on this Mac runs on a broken Python 3.14 (its `pyexpat` cannot load), which
makes the ESP-IDF venv setup fail.

```sh
cd ~/Documents/kid_phone

# build only
~/.platformio/penv/bin/pio run

# find the COM port (the USB-UART bridge shows up as cu.usbserial-* or cu.wchusbserial*)
ls /dev/cu.*

# flash over the COM port, then open the monitor (115200 baud)
~/.platformio/penv/bin/pio run -t upload --upload-port /dev/cu.usbserial-XXXX && \
~/.platformio/penv/bin/pio device monitor -p /dev/cu.usbserial-XXXX -b 115200
```

If the upload cannot connect, hold BOOT, tap RST, release BOOT, and retry.
Ctrl-C quits the monitor. After editing `sdkconfig.defaults`, delete
`sdkconfig.esp32s3` so the change is picked up.

Partitions (`partitions.csv`): `nvs` 0x9000 (24 KB), `phy_init` 0xf000,
one `factory` app at 0x10000. The app partition is 0xFF0000 (about 16 MB,
the rest of the N16R8's flash) since 0.8.0, up from 0x7F0000 in 0.7.0 and
3 MB before that, because each prompt language adds about 1 MB of PCM.
From 0.8.0 the firmware no longer fits an N8 (8 MB flash) board. `nvs` and
`phy_init` did not move, so `pio run -t upload` from 0.6.x or 0.7.x keeps
every setting (it writes the new partition table with the bootloader and
app). No OTA partitions.

`sdkconfig.defaults` adds, among others, `CONFIG_LWIP_MAX_SOCKETS=16`,
`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y` and `CONFIG_LWIP_SNTP_MAX_SERVERS=2`
(two NTP servers).

### Browser flasher

`scripts/build_web_bin.sh` merges bootloader, partition table and app into
`web/firmware/kid_phone.bin` (offset 0); see "Web installer" at the end.
ESP Web Tools detects the firmware's Improv Serial and asks for WiFi right
after flashing. A published image must be built without `src/secrets.h`.

## Configuration (developer notes)

All runtime config lives in NVS, namespace `kidphone` (`src/config_store.c`):

| Key | Type | Written by |
|---|---|---|
| `w0_ssid`/`w0_pass` .. `w4_ssid`/`w4_pass` | str | up to 5 saved WiFi networks, oldest first, packed from slot 0 (empty password = open network). Improv Serial (only after the connection works) and `POST /api/wifi/add` / `remove` |
| `wifi_ssid`, `wifi_pass` | str | legacy (older firmware kept its one network here). At boot it is moved into the list once (into the first free slot; with a full list the oldest is dropped), committed, and only then the old keys are erased, so a power cut never loses it |
| `sip_domain`, `sip_user`, `sip_pass` | str | Twilio provisioning |
| `caller_id` | str | provisioning (the Twilio number, E.164) |
| `tw_sid` | str | provisioning (Account SID, not a secret; prefills the page and enables the numbers-only update) |
| `c0_name`/`c0_num` .. `c23_name`/`c23_num` | str | provisioning or `POST /api/contacts`; slot i = button i, empty number = unused. Slots 0-3 are the keys older firmware wrote, so they load unchanged. Since 0.5.0 an empty value is erased instead of written (missing = empty, also for older firmware), so unused slots take no NVS space |
| `c0_sch` .. `c23_sch` | blob, 111 bytes | same; availability schedule, missing = always available (erased when off with no times) |
| `pins` | blob, 66 bytes | `POST /api/pins`; which GPIO is each button and light. Missing, unreadable or invalid = the original wiring (buttons 4-7, lights 15-18), so phones from before 0.5.0 behave as before |
| `provisioned` | u8 | provisioning (1 = done; trusted only if the SIP account and at least one number exist) |
| `tw_key_sid`, `tw_key_sec` | str | provisioning; restricted Twilio API key (`SK...`) and its secret, used only for number updates. A sid without a secret = a key Twilio rejected, deleted on the next token run |
| `tw_svc`, `tw_env` | str | provisioning; Serverless service and environment SIDs the key updates |
| `max_call_min` | u16 | `POST /api/settings`; longest call in minutes, 1..120, missing or out of range = 30 |
| `bed_on` | u8 | `POST /api/bedtime`; 1 = bedtime on, missing = off (configs from before 0.4.0 load unchanged) |
| `bed_start`, `bed_end` | u16 | same; bedtime window in minutes of the day, home time, missing or out of range = 1170 (19:30) / 420 (07:00) |
| `home_tz`, `home_tz_name` | str | same; home time zone (POSIX TZ rule) and the IANA name the page picked it from (display only), missing = not set yet |
| `c0_sec` .. `c23_sec` | u8 | provisioning or `POST /api/contacts`; secret message mode of slot i: 1 = long press, 2 = secret button only. Missing (also every phone before 0.6.0) = off; erased when off |
| `c0_mail` .. `c23_mail` | str | same; where slot i's secrets are emailed. Only kept while `c<i>_sec` is set (erased with it), so 24 unused slots cost nothing |
| `smtp_host`, `smtp_port`, `smtp_sec` | str, u16, u8 | `POST /api/secret`; the parent's mail server for secrets, `smtp_sec` 0 = SSL/TLS from the first byte (465), 1 = STARTTLS (587). Missing host = secrets off |
| `smtp_user`, `smtp_pass` | str | same; login (a full email address, also the sender) and app password. The password is never returned by any endpoint and never logged |
| `smtp_from`, `kid_name` | str | same; sender name on the email (missing = "Kid Phone") and the child's name for the subject (missing = none); erased when empty |
| `sec_max_s`, `sec_cap_hr`, `sec_bed` | u16, u8, u8 | same; longest secret 10..120 s (missing = 60), secrets per hour 1..20 (missing = 5), 1 = allowed at bedtime (missing = no; erased when off) |
| `lang` | u8 | `POST /api/settings`; language of the spoken prompts (`prompt_lang_t`): 1 = Catalan, 2 = Spanish, 3 = French, 4 = Italian, 5 = Dutch, 6 = German, 7 = Vietnamese, 8 = Brazilian Portuguese (0.8.0). Missing (also every phone before 0.7.0) = English; erased when set back to English |
| `emerg_taps` | u8 | `POST /api/settings`; emergency override, quick presses of one button that call past bedtime and the schedule, 5..50. Missing (also every phone before 0.7.3) or out of range = off; erased when turned off |
| `ring_s` | u8 | `POST /api/settings`; seconds Twilio rings the other phone on an outgoing call, 10..60 (0.8.2). Missing or out of range = 30; the default is erased, not written |
| `tw_prog` | u8 | provisioning; the call program version the last full setup installed (`APP_TW_PROGRAM_VERSION`), missing = 0 (set up before the marker) |
| `hs_layout`, `hs_flags` | u8 | `POST /api/handset`; handset troubleshooting options (USB buffer layout; speaker-only test, keep volume, detailed USB log), read at boot |
| `c0_in` .. `c23_in` | u8 | provisioning or `POST /api/contacts`; 1 = slot i's number may call the phone (0.9.0). Missing = no; erased when off or when the slot has no number |
| `x0_name`/`x0_num` .. `x7_name`/`x7_num` | str | same; up to 8 numbers (E.164) that may call the phone but have no button, packed from 0. Missing = none. A changed set of numbers is saved only once Twilio has it live |
| `in_code` | str | same; 4 to 8 digits a listed caller must type before the phone rings (Function variable `CALLER_CODE`). Missing = no code; erased when empty. Never logged |
| `ring_gpio` | i8 | `POST /api/pins`; GPIO of the ringer speaker, from the same assignable pool and never a button or light pin. Missing = no ringer (-1 is erased). Kept beside the `pins` blob, so blobs from before 0.9.0 load unchanged |
| `ring_vol` | u8 | `POST /api/settings`; ringer loudness 0..100, missing = 60 (the default is erased) |
| `tw_in` | u8 | provisioning; 1 = the last full setup pointed the Twilio number's voice URL at the call program. Missing = no (older firmware, or the number answers calls for something else) |
| `phone_key` | str | provisioning; 32 random characters, also set as the Function variable `PHONE_KEY`. Every incoming INVITE must carry it in `X-Kidphone-Key`. Fresh on every full setup, never logged, never returned by any endpoint. Missing = every incoming call is refused |

Schedule blob (`sched_blob_t` in `config_store.c`, packed, little endian):
`version` u8 (1), `enabled` u8, `nwin` u8, `tz` char[48] (POSIX TZ rule),
`tz_name` char[40] (IANA name, display only), then 4 windows of `days` u8
(bit 0 = Sunday .. bit 6 = Saturday), `start_min` u16, `end_min` u16. A
window starts on each set day at `start_min`; `end_min <= start_min` runs
into the next day, equal means 24 hours. A blob with another version or size
is ignored (contact always available).

Pins blob (`pins_blob_t` in `config_store.c`, packed): `version` u8 (1),
`count` u8 (1..24 buttons), `button` int8[32], `lamp` int8[32]. Slot i < count
has a button GPIO and a light GPIO or -1 (no light); slots from count on are
-1. Room for 32 slots so a later firmware can add more without a new
version. The NVS partition is only 24 KB (6 pages, about 630 usable 32-byte
entries): a phone with all 24 contacts filled in and scheduled, each with
secret messages and a 63 character email, and the email account set up, uses
about 400 of them (a string takes one entry plus one per 32 bytes; the
schedule blob six). That is why empty values are erased instead of written.

The Twilio Auth Token is never stored: it lives in the provisioning task's
RAM and is zeroed when the task ends. It is never logged, and no endpoint ever
returns a password. Phone numbers are logged masked to the last 4 digits.

What the phone does keep is a restricted Twilio API key ("numbers" key,
friendly name `kidphone-<suffix> numbers`, the same suffix as the SIP login),
created through `iam.twilio.com` with exactly this policy:

```json
{"allow":["/twilio/serverless/environments/read","/twilio/serverless/builds/read","/twilio/serverless/builds/create","/twilio/serverless/variables/list","/twilio/serverless/variables/create","/twilio/serverless/variables/update","/twilio/serverless/deployments/create"]}
```

It can read the environment, read and create builds, set the variables and
deploy, which is what a number change needs, and nothing else (checked by
hand 2026-10-18 for the policy without builds: calls, account, services and
functions all answer 401). `builds/read` and `builds/create` came in 0.7.2:
Twilio refuses to deploy the build that is already live (409, error 20409),
so a number change deploys a copy of it. A key made before 0.7.2 lacks them;
its first number change fails at the build, the page asks for the Auth Token,
and that run replaces the key with one that has the current policy. Since
0.9.0 the same permissions also set `INCOMING`, `INCOMING_EXTRA` and
`CALLER_CODE`, so changing who may call in, or the code, needs no token
either. Worst case for a leaked key: someone can read and change the call
program's variables (who may be called, who may call in, the caller code,
`CALLER_ID`, the phone key), or build and deploy function and asset
versions already in the service (it cannot upload code). The phone still
checks every incoming caller against its own list. The secret is
never logged and never returned by any endpoint; `/api/status` only says
whether a key exists. A factory reset erases it (the key itself stays in the
Twilio account until the next setup on that account deletes it, or the
parent deletes it under Console > Account > API keys).

`src/secrets.h` is an **optional developer override** (gitignored, template
`src/secrets.h.example`). If present and NVS is empty, it seeds NVS at boot
(`WIFI_SSID`, `WIFI_PASS`, `SIP_DOMAIN`, `SIP_USER`, `SIP_PASSWORD`,
`TEST_DEST_NUMBER` as contact 0, optional `CALLER_ID`), and
`WIFI_STATIC_IP` / `WIFI_STATIC_GW` still skip DHCP. Placeholder values from
the example are ignored. Because seeding runs on every boot with empty NVS,
a board built with secrets.h comes back configured after a factory reset:
build without it to test the real setup flow. The build works with or
without the file.

### Improv Serial

`src/improv.c` speaks Improv Serial (improv-wifi.com/serial) on UART0, the
COM port, at 115200, the same port as the logs. The UART driver is installed
and stdout is routed through it, so a log line can never split a packet;
outgoing packets are framed as `\n<packet>\n` because the browser only parses
packets at the start of a line. Nothing else reads UART0 RX. Handled RPCs:
WiFi settings (state Provisioning; the phone leaves whatever network it is on
and tries this one for up to 20 s; on success it is **added** to the saved
networks, or its password updated if that SSID is already saved; the others
stay. With 5 already saved the oldest one makes room. Reply Provisioned with
`http://kidphone.local/` and `http://<ip>/`. On failure: error "unable to
connect", nothing is saved, and the phone goes back to its saved networks),
current state, device info (`kid_phone`, app version, `ESP32-S3`, `Kid
Phone`), WiFi scan (an empty list during a call). Others get "unknown RPC
command".

### WiFi connection policy

`src/wifi.c` runs one manager task that owns every connect, disconnect and
scan, so driver events and requests never race:

- At boot and after every disconnect: an all-channel active scan, then the
  saved networks that were seen are tried strongest RSSI first. Each attempt
  keeps `WIFI_ALL_CHANNEL_SCAN` + `WIFI_CONNECT_AP_BY_SIGNAL`, so it joins
  the strongest access point of that SSID. If the scan saw a hidden network,
  failed, or came back empty, saved networks it did not see are tried after
  those (one may be the hidden one).
- An attempt fails on a disconnect event (wrong password, not found) or
  after `APP_WIFI_ATTEMPT_MS` (20 s, covers association, handshake and
  DHCP); the next candidate follows. When none works: wait
  `APP_WIFI_BACKOFF_MIN_MS` (10 s), doubling to `APP_WIFI_BACKOFF_MAX_MS`
  (60 s), then rescan. Never gives up; the pause resets to 10 s after a
  successful connect, and saving a network while offline starts a new round
  at once.
- Connection history (RAM only, reset at boot): every attempt end, and every
  drop of an established connection, goes into a ring of 8
  (`wifi_attempts()`), with the RSSI that network had in the scan before it.
  Every finished scan (the round's or the setup page's) also updates each
  saved network's last RSSI, and every attempt its last result
  (`wifi_net_info()`); re-saving a network from the page clears its last
  result. Disconnect reasons map to results: 15, 202, 204 = wrong password;
  201, 210 to 212 = not found; the attempt timer = timed out, or no IP when
  the access point had associated (DHCP never answered).
- A disconnect event whose SSID is not the network being tried (or on) is a
  late event from an earlier attempt and is ignored, so it cannot cut short
  the next attempt.
- No roaming: a working connection is kept until it drops. The one
  exception is removing the connected network on the setup page: the phone
  leaves it about 1.5 s after replying and runs a new round.
- The driver's own NVS copy of the config is off (`WIFI_STORAGE_RAM`), so
  switching networks writes no flash.
- Everything that depends on WiFi reads `wifi_is_connected()`, which is
  only true with an IP: status LED, contact LEDs, the "isn't connected"
  prompt, SNTP (started once, keeps running across networks), mDNS (the
  component re-announces `kidphone.local` on every new IP). SIP reads the
  local IP at the start of each call and both sockets are bound to
  `INADDR_ANY`, so the next call after a switch uses the new address and
  learns the new NAT mapping. A call in progress when the WiFi is gone for
  `APP_SIP_NET_LOSS_MS` (10 s), or when the phone shows up with a different
  local IP, is ended locally (result kind `network`, the phone says "The
  phone isn't connected"), since nothing can reach its old addresses.

### Setup web page

`esp_http_server` on port 80 plus mDNS `kidphone.local` (`src/setup_server.c`,
page in `src/setup_page.html`, embedded in flash, no external assets). The
phone only has the station interface, so it is only reachable on the home LAN.

| Endpoint | What |
|---|---|
| `GET /` | setup page |
| `GET /api/status` | `secret` {`configured` (host, login and password saved), `smtp_host`, `smtp_port`, `smtp_security` ("tls" or "starttls"), `smtp_user`, `has_password` (never the password), `from_name`, `kid_name`, `max_seconds`, `hourly_cap`, `bedtime_ok` and the bounds, `last` {`seq`, `state` (none, recording, queued, sending, retrying, sent, failed, discarded), `message`, `slot`, `seconds`, `ago_s`, `utc` when recorded}, `test` {`seq`, `state`, `message`}, `last_hour`, `waiting`, `recording`}, each contact's `secret` ("off", "hold", "dedicated") and `email`, `settings` {`max_call_minutes` and its bounds, `ring_seconds` and its bounds, `ring_volume` and `ring_volume_hi`, `lang` ("en", "ca", "es", "fr", "it", "nl", "de", "vi" or "pt-br"), `emergency_taps` (0 = off) and its bounds, `emergency_gap_ms`, `emergency_last` {`slot`, `ago_s`} once an override was used since boot}, `bedtime` {`enabled`, `start`, `end` ("HH:MM", home time), `tz`, `tz_name`, `scheduled` = on with a valid home time zone, `active` = asleep now}, WiFi, Twilio (provisioned, caller ID, account SID, SIP user, `login_current`, `numbers_key` = a restricted key is stored), one contact slot per wired button with schedule, `available`, `next` {day, time} in their time zone, `time_synced`, handset, call state and contact, last call result (`code`, `kind`, `message`), setup progress (`state`, `run`, `steps`, on failure `error`, `hint`, `needs_token`). Incoming calls (0.9.0): each contact's `incoming`; `pins.ringer`; `incoming` {`enabled` (anyone may call in), `max_extra`, `extra` [{`name`, `number`}], `code` (the saved caller code, "" = none) with `code_min` / `code_max`, `number_routed`, `program_ready` (the call program is new enough), `key_ready` (a phone key is stored; only whether), `registered`, `reg_state` ("OFF", "REGISTERING", "REGISTERED", "FAILED"), on failure `reg_code` (SIP status of the last REGISTER answer, 0 = none) and `reg_error`}; `call.incoming` {`slot` (the button that answers, -1 = any), `name`, `ringing`} while someone is calling or talking; `call.last.incoming` and `call.last.caller` |
| `POST /api/contacts` | `{contacts:[{name, number, schedule:{enabled, tz, tz_name, windows:[{days, start, end}]}, secret, email, incoming} x up to 24], incoming_extra:[{name, number} x up to 8], incoming_code}` (a number or a secret mode on a slot with no button pin: 400; `secret` "hold" needs a number, "dedicated" must have none, either needs a plain `email`). `incoming` (true = that number may call the phone) only counts on a slot with a number. `incoming_extra`: E.164 numbers, none twice, none that is already a contact's (tick `incoming` there) or the phone's own Twilio number (400 otherwise); `incoming_code`: "" or null = no code, else 4 to 8 digits (spaces dropped). Either left out keeps the saved list or code. A phone not set up with Twilio can save secret buttons only (no numbers, no extra callers, no code) here; saves names, button order and schedules without a token. If the set of numbers, the set of numbers that may call in, or the code differs from what Twilio has and a numbers key is stored: 202 `{updating: true, run}`, the key run starts (progress in `/api/status`; if Twilio rejects the key it fails with `needs_token`). No key: 409 `{needs_token: true}` |
| `POST /api/provision` | `{account_sid, auth_token, contacts, incoming_extra, incoming_code, full}` (202 `{ok, message, run}`); `incoming_extra` and `incoming_code` as for `/api/contacts`, left out = the saved ones. Already set up with its own login, same account, `full` not true: numbers-only update. Otherwise the full setup. `account_sid` may be omitted once stored. Old `contact_name`/`contact_number` still accepted |
| `POST /api/settings` | `{max_call_minutes, lang, emergency_taps, ring_seconds, ring_volume}`, any may be left out (400 if all are): a whole number 1..120, one of the nine language codes above, 0 or null (off) or a whole number 5..50, and for `ring_volume` (the ringer loudness) a whole number 0..100 (400 otherwise; nothing is saved if any is bad). A new `lang` applies to the next prompt and the next call's INVITE, a new `emergency_taps` to the next press, a new `ring_seconds` (whole number 10..60, sent as `X-Kidphone-Ring` on each INVITE) to the next call, a new `ring_volume` to the next ring. No token |
| `POST /api/prompt/sample` | `{}`: play "They didn't answer the phone." on the handset in the saved language. 409 without a handset, during a call or while a secret is going |
| `POST /api/handset` | `{"action": "tone"}`: 3 s test tone on the earpiece (409 without a handset or when busy). `{"layout": 0\|1, "mic_off", "keep_volume", "verbose"}`: save the handset troubleshooting options and restart in 1 s |
| `POST /api/secret` | `{smtp_host, smtp_port, smtp_security, smtp_user, smtp_pass, from_name, kid_name, max_seconds, hourly_cap, bedtime_ok}`: secret message email account and limits. `smtp_pass` missing or empty keeps the saved one (spaces are removed, as app passwords are shown in groups), `clear_password: true` erases it. 400 on a bad host, port, login (must be an email address) or out-of-range limit. Device only, no token |
| `POST /api/secret/test` | `{}`: a text-only test email to the login's own address with the saved settings; 202, the outcome in `/api/status` `secret.test` (409 if not set up, no WiFi, or an email is already being sent) |
| `POST /api/bedtime` | `{enabled, start, end, tz, tz_name}`: times as "HH:MM" or minutes of the day (home time), `tz` a POSIX TZ rule. 400 if a time is missing or out of range, if on with equal times, or if `tz` does not parse (required when on). Device only, no token |
| `POST /api/pins` | `{buttons:[{button, lamp} x 1..24], ringer}`: GPIO of each button and its light (`lamp` -1 or null = no light), in button order, and the ringer speaker (`ringer` -1 or null = none, left out = keep the saved one). 400 if a pin is not in the assignable list or used twice; 409 while setup runs, or if a button that would go away still has a number or a secret mode (clear and save it first). Applied live within about 100 ms. `GET /api/status` has `pins` {`max`, `assignable`, `buttons`, `ringer`}. Device only, no token |
| `POST /api/call` | `{contact: i}` test call, same rules as button i (409 if outside their hours, or while a secret is being recorded) except bedtime, which does not apply to it (the parent testing). 409 while an incoming call rings |
| `POST /api/ringer/test` | `{}`: ring the ringer speaker for 3 s at the saved volume. 409 with no ringer pin, or when the phone is not idle |
| `POST /api/hangup` | hang up; while an incoming call is still ringing, decline it (603) |
| `GET /api/wifi` | `{connected, state` ("connected", "connecting", "scanning", "waiting", "no networks")`, ssid, rssi, ip, max, uptime_s, saved: [{ssid, secured, connected, in_last_scan, last_rssi, last_seen_ago_s, last_result, last_text, last_reason, last_try_ago_s}], attempts: [{ssid, rssi, result, text, reason, at_s, ago_s, improv}]}`. `attempts` = the last 8, newest first (RAM only, since boot). `result`/`last_result` is one of `connected`, `wrong_password`, `not_found`, `timeout`, `no_ip`, `dropped`, `other`; `text` is the plain-English version shown on the page; `reason` is the driver's disconnect reason (0 = none). History fields are left out when unknown: `in_last_scan` before the first scan, `last_rssi`/`last_seen_ago_s` if no scan saw it, `last_*` result fields if it was never tried, `rssi` if the scan before that attempt did not see it, `improv` unless true. The same object is `wifi` in `/api/status`. Never a password |
| `POST /api/wifi/scan` | `{}`. Blocks a few seconds; `{networks: [{ssid, rssi, bars (1-4), secured, saved, connected}]}`, one entry per SSID (strongest access point), strongest first, hidden networks left out. The connection stays up. 409 during a call (the scan would pause the audio), 503 if the radio is busy |
| `POST /api/wifi/add` | `{ssid, password}`: SSID 1..32 bytes (not trimmed), password empty (open) or 8..63 characters (400 otherwise). Same SSID = new password (`updated: true`). 409 when 5 are saved and this one is new. The current connection is kept |
| `POST /api/wifi/remove` | `{ssid, confirm}`: 404 if not saved; 409 if it is the only saved network; 409 `{needs_confirm: true}` if the phone is on it and `confirm` is not true. With confirm the phone leaves it after the reply and joins the best other saved network |
| `POST /api/factory_reset` | `{confirm: "RESET"}` (exactly, checked on the phone; 400 otherwise, 409 while setup runs). Replies 202, then about 0.5 s later stops any call, erases the `kidphone` NVS namespace and the WiFi driver's copy, and reboots into setup |

POST bodies must be `application/json` (a cross-site page cannot send that
without a CORS preflight, which is never answered), and the Host header must
be `kidphone.local` or an IP literal (DNS rebinding). No other auth in v1:
anyone on the LAN can rerun setup, place a test call or factory reset the
phone.

### Twilio provisioning

`src/twilio_provision.c`, its own task (16 KB stack, TLS buffers in PSRAM),
HTTPS with the ESP-IDF certificate bundle, Basic auth SID:token (key runs:
key sid:secret). Only `api.twilio.com`, `serverless.twilio.com`,
`serverless-upload.twilio.com` and `iam.twilio.com` are contacted. Every step reuses what an earlier run created, so it is safe to
rerun ("Run setup again" on the page reruns it).

Retries: a request that fails in transport ("could not reach Twilio") or
gets 429 or 5xx is tried up to 4 times in all, 1 s, 2 s and 4 s apart
(`APP_PROV_HTTP_TRIES`, `APP_PROV_RETRY_MS`). GETs, DELETEs (a 404 on a
repeat counts as done), updates and creates whose duplicate is harmless
(function or asset version, build, deployment) retry freely. Creates that must exist
once (credential list, credential, SIP domain, credential mapping, service,
environment, function, asset, variable, numbers key) are retried on their own only
when the request provably never reached Twilio (the connection failed before
the whole request went out) or got 429. When a create may have reached
Twilio without an answer, the phone looks it up by name before trying again
and uses it if it is there; for the numbers key, whose secret only comes in
the create answer, it deletes any key with the phone's key name instead.
The SIP login is saved the moment Twilio accepts the new password, and the
contacts (with the incoming list and the caller code) the moment the
deployment with the new `ALLOWED` / `INCOMING` / `CALLER_CODE` is live, so
a run that stops later cannot leave the phone out of step with Twilio.

1. `GET Accounts/{SID}.json`: verify credentials, account active (trial noted).
2. `GET IncomingPhoneNumbers.json`: first number with voice = caller ID, else
   "Buy a phone number in Twilio first". Its sid, current voice URL and any
   TwiML app or trunk are kept for step 6b.
3. Credential list `kid-phone`, credential `kidphone-<last 3 bytes of the
   WiFi STA MAC in hex>` (e.g. `kidphone-a1b2c3`, unique per phone) with a
   fresh random 32-char password (existing passwords cannot be read back, so
   it is updated each run). Credentials whose username starts with
   `handset1` (older firmware) are deleted from that list; other
   `kidphone-*` credentials are other phones on the same account and kept.
4. SIP domain with friendly name `kid-phone`, else
   `kidphone-<6 hex>.sip.twilio.com`; credential list mapped under
   `Auth/Calls/CredentialListMappings` and, since 0.9.0, under
   `Auth/Registrations/CredentialListMappings` (so the phone can REGISTER
   for incoming calls; a failure there is a "Warning:" step, since outgoing
   calls do not need it). If another list
   mapped on the domain (either mapping API) holds the same username, the
   progress log shows a warning: Twilio may then check the wrong password and
   answer 403 after a correct-looking login (what happened on 2026-10-10).
5. Serverless service `kid-phone`, environment `prod`, function `voice`,
   assets `no-answer` and `no-answer-<lang>` for every other prompt
   language (ca, es, fr, it, nl, de, vi, pt-br; each looked up by name
   before it is created); upload `twilio/voice.js` (embedded at build
   time, one source of truth) as `/voice`, protected, and
   `twilio/no_answer.wav`, `no_answer_<lang>.wav` as `/no-answer.wav`,
   `/no-answer-<lang>.wav`, public (the
   spoken "They didn't answer the phone." in each prompt language for the
   Function's `<Play>`; only that sentence, nothing about the family),
   uploaded one at a time (each about 17 KB, one buffer of the clip plus
   1 KB); one build with the function version, all the asset versions and
   `APP_PROV_FN_DEPS`; poll until completed (2 min
   timeout); set the variables `CALLER_ID`, `ALLOWED`, `INCOMING`,
   `INCOMING_EXTRA`, `CALLER_CODE`, `SIP_USER`, `SIP_DOMAIN` and
   `PHONE_KEY` (below); deploy; save the contacts, the incoming list, the
   code, the phone key and `APP_TW_PROGRAM_VERSION` (NVS `tw_prog`). A phone whose saved value is
   lower than the firmware's (0 = set up by firmware before this marker)
   shows "Run setup again" in the Status box. Bump the constant whenever
   `twilio/voice.js` or an asset changes (3 since 0.7.0: the language
   assets; 5 in 0.8.2: the ring time; 6 in 0.9.0: incoming calls). A rerun uploads a new function and asset versions (the old ones
   stay unused, like before). All the clips are always installed, so a
   language change on the phone needs no Twilio run.
6. SIP domain `VoiceUrl = https://<env domain>/voice` (POST), then
   `SipRegistration=true` in a request of its own (a refusal is a
   "Warning:" step).
6b. The Twilio number's `VoiceUrl` = the same URL (POST), so calls to the
   number reach `voice.js`, which rejects everyone not on the incoming
   lists. Done on every full run, even with incoming calls off, so a
   stranger is turned away instead of hearing Twilio's demo answer. Left
   alone, with a "Warning:" step, when the number already answers calls for
   something else: a voice URL that is neither empty, Twilio's
   `demo.twilio.com` answer nor a `kid-phone-...-prod.twil.io/voice` URL, or
   a TwiML app or trunk. Never fails the setup; the outcome is saved as
   `tw_in` (the Status card's "answers calls for something else").
7. Save account SID, SIP domain/user/password, caller ID, contacts with
   schedules, `provisioned=1`.
8. Numbers key: `DELETE iam.twilio.com/v1/Keys/{old sid}` if one is stored
   (failure ignored), then `POST iam.twilio.com/v1/Keys` (`KeyType=restricted`,
   the policy above); save key sid, secret, service and environment SIDs. A
   failure is a "Warning:" step, not a failed setup, and leaves no key, so
   number changes ask for the Auth Token as before.

Numbers-only update with the token (numbers changed on a phone already set
up with its own login, no usable key): 1, find the `kid-phone` service and
`prod` environment, copy the live build (below), set `ALLOWED`, `INCOMING`,
`INCOMING_EXTRA` and `CALLER_CODE`, deploy the copy, save the contacts (with
the incoming list and the code), then replace the numbers key (phones set up by older
firmware get one here, and a key from before 0.7.2 gets the current policy). If anything is
missing it falls back to the full run. **Run setup again** on the page
always does the full run (fresh password, fresh key).

Numbers-only update with the key (the usual case, started by **Save**): no
account check (the key cannot read the account), `GET` the stored
environment for its `build_sid`, copy the live build, set `ALLOWED`,
`INCOMING`, `INCOMING_EXTRA` and `CALLER_CODE`, deploy, save the contacts
(with the incoming list and the code). The key cannot touch the phone
number or the SIP domain: only a full run turns on registration and routes
the number. On 401 / 403 / 404 (key deleted, service or environment
gone, a key from before 0.7.2 that may not build) the run fails
with `needs_token`, the stored secret is dropped, and the page asks for the
Auth Token and reruns the update the token way.

Every failed step adds a `Failed: <step> (HTTP <status>)` line to the
progress log (and a `key run failed at "<step>": HTTP ...` line on the
serial log). The page keeps the edits until the run is confirmed: it says
"Saved. Button 2 (Name) now calls ...1234." only after `/api/status` shows
the run done and the new numbers stored; any other outcome shows the error
under **Save** with **Try again** and **Use the Auth Token instead**. The
status card's **Changing numbers** row shows whether a numbers key is stored.

Both numbers-only updates copy the build that is live: `GET
Builds/{build_sid}`, then `POST Builds` with the same `FunctionVersions`,
`AssetVersions`, `Dependencies` and `Runtime`, poll until completed, set
`ALLOWED` (and the incoming variables), deploy the new build. Variables only take effect with a
deployment, and Twilio answers 409 (error 20409, "Environment already has
requested deployment") to deploying the live build itself, which is why 0.7.1
and earlier could not change numbers after the first setup. A Twilio build
holds its function and asset versions, so the no-answer clip stays deployed
and the key needs no function or asset permissions. It also means they never install a
newer `voice.js`: only the full run does (hence the "Run setup again" note).
Variables belong to the environment, not the build, so `CALLER_ID`,
`SIP_USER`, `SIP_DOMAIN` and `PHONE_KEY` stay as the last full run set them
and the phone's stored key keeps matching.

Call program variables for incoming calls (0.9.0):

| Variable | What |
|---|---|
| `INCOMING` | comma separated E.164 numbers of the contacts with **Allow incoming calls** ticked, each once |
| `INCOMING_EXTRA` | the other numbers that may call in (no button). Separate from `INCOMING` because 24 contacts plus 8 extras could pass Twilio's 450 character limit for one variable value |
| `CALLER_CODE` | the code callers type first, 4 to 8 digits |
| `SIP_USER`, `SIP_DOMAIN` | where an incoming call is put through: the phone's registered login `sip:SIP_USER@SIP_DOMAIN` |
| `PHONE_KEY` | the phone key, fresh on every full run (also in NVS `phone_key`) |

Twilio wants a value for every variable, so an empty list or no code is
set as `none`, which `voice.js` ignores.

The phone key exists because the phone's SIP port is reachable from the
internet once it registers: anyone who found it could otherwise send an
INVITE of their own posing as a listed caller and skip the Function's
checks. Only the call program knows the key, and it puts it on every
incoming INVITE as the `X-Kidphone-Key` header. The phone answers 403 to
an INVITE without the right key (compared in constant time), refuses every
incoming call while no key is stored, and drops INVITEs unanswered while
it is not registered. The key is never logged (the SIP log redacts the
header) and never returned by any endpoint.

### Availability schedules and the clock

`src/schedule.c`. SNTP (`esp_netif_sntp`, servers `pool.ntp.org` and
`time.google.com`) starts once WiFi is up. A task re-evaluates every contact
each second and right after any config change; the contact lights and the
buttons use the result. Not synced yet: every contact is available, logged
once, and the page shows "Clock not synced".

Time zones: each schedule stores a POSIX TZ rule (`EST5EDT,M3.2.0,M11.1.0`),
picked on the page from a built-in table of about 80 IANA zones (defaults to
the browser's own zone). newlib has one process-wide TZ, and its `setenv()`
leaks the old string whenever the new value is longer, so swapping TZ per
contact is not used. `src/tz_posix.c` evaluates the rule itself from UTC
with integer math (names, offsets, `Mm.w.d`, `Jn`, `n`, transition times up
to 167 h, southern hemisphere rules). It was checked on the host against
macOS tzdata 2026c for every zone in the table, every 30 minutes over three
years from 2026-10-10, with no mismatch. Note tzdata 2026c: British Columbia
and Alberta stay on summer time from November 2026, so the table lists them
as `MST7` and `CST6`.

A window is evaluated on a circular week of 10080 minutes, so 22:00 to 01:00
and Saturday into Sunday wrap naturally. "Next available" is the nearest
window start, shown in the contact's own time.

### Bedtime

`schedule_bedtime_eval()` in `src/schedule.c`: one window every day, in the
home time zone (`home_tz`, the same POSIX TZ evaluation as the schedules),
on a circular day of 1440 minutes, so 19:30 to 07:00 wraps past midnight.
The schedule task caches it each second (`schedule_bedtime_active()`) and
logs each change. While it is active the contact lights are all off
(`contact_leds.c`; a call already going keeps blinking and is never hung up
by bedtime) and an idle press plays `sleep_time` and the short busy tone
(`on_press_idle()` in `main.c`, checked before the WiFi, setup and schedule
checks). Not synced yet, off, or no valid home time zone: never active, so a
clock problem never blocks a call. `POST /api/call` skips it on purpose.
Incoming calls use the same evaluation in `app_incoming_check()` but fail
closed: at bedtime, and while a bedtime is scheduled but the clock has not
synced, an incoming INVITE gets 486.

### Emergency override

`main.c`, button task only (`run_press()`, `emergency_fire()`,
`emergency_poll()`). Every contact press edge outside a secret is first
counted in a **run**: a press of the same button within
`APP_EMERGENCY_GAP_MS` (1500 ms) of the previous press continues it,
anything else (a longer gap, another button, a 1.5 s hold on a long-press
button, a secret starting) starts a new one. Presses count whether or not
they do anything: during a prompt, the busy tone and the 3 s cooldown alike.
On a long-press secret button the press edge counts and the call decision
still comes on the release, so quick taps there work the same.

- A run hears its refusal prompt once (`refuse()` marks it told); its later
  presses log `press N of a run` and play nothing. This also applies with
  the override off, so a child pressing on never stacks up prompts.
- With `emerg_taps` = N > 0, the press that brings the run to N (and any
  later one in the run) on a contact that is blocked by bedtime or by their
  schedule fires the override: the busy tone is cleared, `app_mode_get()`
  reports `MODE_EMERGENCY` for `APP_EMERGENCY_TONE_MS` (1350 ms: C5 E5 G5 C6
  at 150 ms each, a 150 ms rest, the four again, each note with 5 ms ramps,
  0.10 of full scale like the secret beep) ahead of `MODE_PROMPT`, so a
  prompt still playing is dropped, and when the tone ends the button task
  calls `sip_call_contact()`. The cooldown and a playing prompt do not
  delay it. Bedtime and the schedule are the only rules it skips: an empty
  slot or a secret-only button is not overridden, and no WiFi or no Twilio
  setup play their usual prompt (once; the run is then spent and stays
  quiet). A contact who is available when the run reaches N is not an
  override: the press goes the usual way (a call, or ignored in the
  cooldown). There is no call cap to skip: the only limit on calls is the
  call length, which still ends an emergency call. `POST /api/call` is
  unchanged.
- With N > 0, a call a run started (override or a normal first-press call)
  is protected from the rest of the run: presses on any contact button that
  keep coming within the gap are ignored while it lasts (and for 1 s after
  the request, while the SIP task leaves IDLE), instead of hanging up. The
  first press after a longer pause hangs up as before. With the override off
  a quick second press still hangs up, as in every release before 0.7.3.
- Debounce is unchanged (30 ms stable, 5 ms poll): a tap needs about 30 ms
  down and 30 ms up, so up to about 15 taps a second are counted.
- The log line `BUTTON n: EMERGENCY override after N quick presses
  (bedtime | outside their hours)` and `/api/status` `settings.emergency_last`
  (RAM only) record it. No email: the SMTP path only exists when secret
  messages are set up and has no plain notification flow. An idea for later:
  a text email to the parent through the secret send task.

### Secret messages

`src/secret.c` (steps, recorder hand-off, queue, send task), `src/smtp.c`
(the SMTP client), `src/mime.c` (the message), `src/wav.c` (header and level
boost). The handset streams run whenever it is plugged in (`usb_audio.c`
opens and starts both at enumeration), so a secret needs no SIP call: the
button task plays the start prompt, then `app_mode_get()` reports
`MODE_BEEP` (one 880 Hz beep, `APP_SECRET_BEEP_MS`) and then `MODE_SECRET`,
in which the audio task hands every mic block to the recorder and keeps the
earpiece silent. The recorder low-passes and decimates the mono mic
(48 kHz, 3x, the same Blackman windowed-sinc FIR as the telephone path,
97 taps, corner 6.8 kHz: -0.3 dB at 6 kHz, -24 dB at 7.5 kHz, -56 dB at
8 kHz, below one LSB from 9 kHz on) into 16 kHz mono 16-bit PCM in a PSRAM
buffer taken when the secret starts, sized for the longest allowed secret
(32 KB per second: 1.9 MB at 60 s, 3.75 MB at 120 s) and freed once it has
been sent or given up. Recording starts 150 ms after the beep so the beep
is not in it. The buffer is owned by the button task or the audio task by a
small atomic hand-off (`REC_ON` / `REC_STOP` / `REC_DONE`), so neither side
ever copies it. A handset unplugged mid-secret throws the recording away.

Before sending, the level is raised so the loudest sample sits at about
-3 dBFS, by at most 4x (12 dB): whispered secrets come out audible, loud
ones are left alone. The email is one multipart/mixed message: a short text
part and the WAV, both base64, the subject and any non-ASCII name as RFC 2047
encoded words. The attachment is base64 encoded from the PSRAM buffer about
5 KB at a time straight into the TLS connection, so there is never a second
copy (a 60 s secret is a 2.6 MB email). SMTP: TLS from the first byte (465)
or STARTTLS (587, refused if the server does not offer it, so the password
never goes out in the clear), server certificate checked against the ESP-IDF
certificate bundle, AUTH PLAIN or LOGIN, `APP_SECRET_SMTP_TIMEOUT_MS` on
every step, dot-stuffing on the data. The send task (`APP_SECRET_STACK`,
12 KB of internal RAM for the TLS handshake; the mbedtls buffers are in
PSRAM) waits for WiFi and for any call to end, logs how long each send took
and how much of its stack is left, and retries as described in Setup.
Permanent failures (unknown server name, certificate, login refused,
recipient refused) give up at once; settings saved on the page make a
waiting secret try again right away. A host-side test of the resampler
response, the base64 / MIME writer (parsed back with Python's `email`
package, attachment byte-identical) and the WAV header was run during
development; the SMTP client itself is tested only on the phone.

### Privacy

The phone talks to the parent's own Twilio account (`api.twilio.com`,
`serverless.twilio.com`, `serverless-upload.twilio.com`, `iam.twilio.com`, the SIP domain and
Twilio media servers), to NTP (`pool.ntp.org`, `time.google.com`) for the
clock, and, only if secret messages are set up, to the parent's own mail
server (`smtp.gmail.com` or whatever the card says) with the parent's own
login. Nothing else. A secret's recording lives only in RAM until it has been
sent.

With incoming calls on, the phone also keeps a registration with the
parent's Twilio SIP domain, which keeps a UDP port on the home router open
toward Twilio (see NAT). Nothing is forwarded on the router by hand, and
the phone answers an INVITE only while registered and only with the phone
key and a caller on its own list (otherwise 403, see Twilio provisioning).
The list of who may call in lives in the phone's NVS and in the call
program's variables, and the caller code is shown on the setup page (to
anyone on the home network, like the rest of the page) so the parent can
read it back. Callers' numbers in the phone's log are masked to the last 4
digits; the Function logs them masked as well and never logs the code or
the digits typed.

Progress shows as plain-language steps on the page; failures show Twilio's
message plus a hint.

## Buttons

| State | Action | Result |
|---|---|---|
| idle | short press button i | call contact i (needs WiFi and Twilio setup) |
| idle | short press, bedtime, slot empty or contact outside their hours | spoken prompt, then busy tone for 2.5 s, no call |
| idle | short press while a prompt plays, or within 3 s (`APP_PRESS_COOLDOWN_MS`) after a call ended or failed | ignored (button mashing) |
| idle | more presses of a button within 1.5 s of each other after it said why it cannot call | ignored, no prompt again (counted for emergency calls) |
| idle | emergency calls on: the same button pressed the set number of times, each within 1.5 s of the last, person asleep or outside their hours | four rising notes twice, then the call (any prompt or busy tone stops) |
| calling / ringing / in call, emergency calls on | more presses within 1.5 s of each other, right after the button started this call | ignored (pause, then press, to hang up) |
| calling / ringing / in call | press any button | hang up (CANCEL before answer, BYE after); the 3 s cooldown then starts |
| an incoming call rings | press the caller's button (any button for a caller with no button of their own) | answer (200 OK); the soft ring and the ringer stop |
| an incoming call rings | press another button | ignored (a button never declines a call) |
| in an incoming call | presses within 1.5 s (`APP_ANSWER_GUARD_MS`) of the press that answered | ignored, so a double press does not hang up |
| in an incoming call, after that | press any button | hang up (BYE); the 3 s cooldown then starts |
| in call | call reaches the call length limit (setup page, default 30 min) | BYE, then "Time's up!", then silence |
| idle | "long press" button: press and release within 1.5 s (`APP_SECRET_HOLD_MS`) | call, on the release |
| idle | "long press" button: hold 1.5 s | start a secret for that contact (the release then does nothing) |
| idle | "secret button only": press | start a secret |
| idle | secret press: bedtime (unless allowed), no WiFi, email not set up, over the hourly limit, a secret still waiting to be sent, no handset | "It's sleep time", "The phone isn't connected" or "This phone isn't ready yet" with the busy tone; the others only the busy tone |
| recording a secret | press the same button | stop; under 2 s it is thrown away, otherwise "Shh! Your secret is on its way." and the 3 s cooldown |
| recording a secret | press another button | ignored |

A contact button acts once, on the press edge (it does not wait for the
release). Holding it does nothing more and never repeats: the next action
needs a release and a new press. The one exception is a button set to "long
press" secrets: it calls on the release, since only then is it known that it
was not a hold. Contact buttons cannot change test modes or
reset the phone; those are on the board's BOOT button, out of a child's
reach:

| State | BOOT button (GPIO 0) | Result |
|---|---|---|
| idle | short press (released before 1.5 s) | cycle test modes: auto -> A -> B -> C -> D -> auto |
| any | hold 1.5 s to 10 s, then let go | nothing (the status LED blinks amber from 1.5 s on as a warning) |
| any | hold 10 s | factory reset: stop any call, erase the `kidphone` NVS namespace and the WiFi driver's copy, then reboot into setup once BOOT is released (or after 30 s if it stays held), so the strapping pin is high at the reset |

The setup page can do the same factory reset (`POST /api/factory_reset`,
**Advanced** on the page, type `RESET`).

The onboard RGB light is the phone's status (table above); it flashes white
while an incoming call rings. Each contact light
is on while that person can be called, off when the slot is empty or they are
outside their hours, and blinks while they are being called. While an
incoming call rings, the caller's light blinks fast (every 100 ms) and the
others are off; a caller with no button blinks them all. When the phone
cannot call anyone (no WiFi, or Twilio not set up) every contact light is off.

What the earpiece plays:

- idle, any state (ready, no WiFi, not set up): silence (exact digital
  zeros). With `APP_IDLE_DIAL_TONE 1` instead: no WiFi = slow quiet beep
  (480 Hz, 250 ms every 3 s), Twilio not set up = US reorder (480 + 620 Hz,
  250 ms on/off), ready = US dial tone (mode C)
- a press that cannot call: the spoken prompt for it, then (bedtime, empty
  slot or outside their hours) US busy for 2.5 s, then silence
- emergency override reached: C5 E5 G5 C6 at 150 ms each, a 150 ms rest,
  the same four again (1.35 s), then the call as usual
- after a failed call (4xx/5xx/6xx, no response, DNS, not set up), or a call
  Twilio answered and hung up within 5 s: the spoken prompt for it (table in
  Setup), then US busy, 480 + 620 Hz, 500 ms on/off, for 5 s, then silence
- after the call length limit or a 90 s ring timeout: the spoken prompt, then
  silence
- incoming call ringing: a soft warble (1000 / 1250 Hz flipping every
  40 ms, 2 s on / 4 s off, at 0.06 of full scale), the same pattern as the
  ringer speaker, until it is answered or ends
- calling: nothing until the first provisional response
- ringing: local US ringback (440 + 480 Hz, 2 s on / 4 s off), unless early
  media arrives (a 183 with SDP), in which case the remote audio plays
  instead. Twilio sends a plain 180 with no media, so the ringback is local.
- in call: the remote party; your voice goes out through the mic
- after the call ends (either side): silence

Tones start at phase zero and every start, stop and cadence edge ramps over
5 ms (`APP_TONE_RAMP_MS`); switching away from a tone plays one more 10 ms
block fading to zero first. The prompt clips carry their own 5 ms fades. So
going between silence, prompts and the busy tone does not click.

Placing a call resets any test mode, so the phone always comes back to its
normal idle sound (silence).

### Test modes (BOOT short press, idle only)

Bench checks for the handset audio path (USB audio, the codec chain). The
normal idle sound does not change: without a BOOT press the phone is silent
at idle as above. Mode C is the only way to hear the dial tone by default.


| Mode | What it does | What you should hear |
|---|---|---|
| A | Wideband loopback: mic straight to earpiece | Your own voice, full bandwidth, small delay. |
| B | Telephone loopback: mic, low-pass, decimate to 8 kHz, G.711 mu-law encode and decode, interpolate back up | Your voice, narrow and "phone-like". This is the exact codec chain a call uses. |
| C | US dial tone, 350 Hz + 440 Hz | A steady, slightly beating hum. |
| D | Silence | Nothing (noise floor check). |

### Spoken prompts

The phone speaks nine short sentences (table in Setup), in English, Catalan,
Spanish, French, Italian, Dutch, German, Vietnamese or Brazilian Portuguese
(NVS `lang`, the setup page's **Voice language** card). They are
made offline by `scripts/gen_prompts.py` and committed as raw 16 kHz mono
16-bit little-endian PCM in `src/prompts/`: `<name>.pcm` English,
`<name>_<lang>.pcm` for the others (`_ca`, `_es`, `_fr`, `_it`, `_nl`,
`_de`, `_vi`, `_pt_br`; about 1 MB per language,
embedded with `EMBED_FILES` in `src/CMakeLists.txt` and
`board_build.embed_files` in `platformio.ini`; the two lists must match). The
names stay flat so every embedded symbol is unique
(`_binary_time_up_ca_pcm_start`). `prompts.c` keeps one clip table per
language; `prompt_set_lang()` (at boot from NVS, and on every save) picks the
table, and the audio task looks the clip up when a prompt starts, so one that
is playing finishes in its own language. The phone never synthesizes
speech and never fetches audio. The audio task plays a prompt through its own
FIR interpolator (16 kHz to the earpiece rate, 3x for the 48 kHz handset,
copied to both channels), one 10 ms block per pass like every other mode, so
it cannot stall or underrun the earpiece. A prompt starting a call is
dropped; a handset whose rate is not a multiple of 16 kHz gets tones only.

Voices (each pinned to a revision and sha256 in the script, and each
trained from scratch on openly licensed recordings, so the generated clips
can be redistributed with this repo):

| Language | Voice | Training data | Clip license |
|---|---|---|---|
| English | [Piper](https://github.com/rhasspy/piper) `en_US-ljspeech-high` | LJ Speech, public domain | public domain |
| Spanish | Piper `es_ES-carlfm-x_low` | [carlfm01 Spanish speech](https://github.com/carlfm01/my-speech-datasets), public domain | public domain |
| French | [Kokoro-82M](https://huggingface.co/hexgrad/Kokoro-82M) (Apache-2.0), voice `ff_siwis` | SIWIS French speech synthesis database, CC BY 4.0 | CC BY 4.0 |
| Italian | Piper `it_IT-serena-medium` | synthetic dataset, CC BY 4.0 (model card) | CC BY 4.0 |
| Dutch | Piper `nl_BE-rdh-medium` (Flemish accent, male) | [r-dh/dutch-vl-tts](https://github.com/r-dh/dutch-vl-tts), CC0 | public domain |
| German | Piper `de_DE-mls-medium`, speaker 130 | Multilingual LibriSpeech (OpenSLR 94), CC BY 4.0 | CC BY 4.0 |
| Vietnamese | [VieNeu-TTS v3 Turbo](https://huggingface.co/pnnbao-ump/VieNeu-TTS-v3-Turbo) (Apache-2.0) with the MOSS audio tokenizer (Apache-2.0), preset voice "Mỹ Duyên" | per the model card; training data provenance not independently verified | Apache-2.0 (model terms) |
| Brazilian Portuguese | Kokoro-82M, voice `pf_dora` | per the Kokoro model card (permissive and synthetic data) | Apache-2.0 (model terms) |
| Catalan | [Matxa-TTS v2 central Catalan](https://huggingface.co/BSC-LT/matxa-tts-v2-ca-central-graphemes) (GPL-3.0) with the WaveNext vocoder (Apache-2.0), speaker "ona" | Catalan Common Voice (CC0), then Festcat (CC BY-SA 3.0 ES) and OpenSLR 69 (CC BY-SA 4.0) | CC BY-SA 3.0 ES |

The Catalan clips (`src/prompts/*_ca.pcm`, `twilio/no_answer_ca.wav`) use
the Festcat voice "Ona" and are licensed CC BY-SA 3.0 ES, not Apache-2.0:
voice from the Festcat corpus, Universitat Politecnica de Catalunya
(https://festcat.talp.cat); speech model Matxa-TTS by the Barcelona
Supercomputing Center, Projecte Aina and ILENIA. Reuse them under the same
license, with that credit.

The CC BY 4.0 clips (`_fr`, `_it`, `_de`) need credit when reused: SIWIS
database (Honnet et al., Idiap) for French, the Serena voice card for
Italian, Multilingual LibriSpeech (Pratap et al., OpenSLR 94) for German.

Why these voices: the higher-quality Piper Catalan and Spanish voices, and
most Piper French, Dutch and German voices, are fine-tuned from `lessac`
(Blizzard research license) or `ryan`, and the Aina
multi-accent Catalan voices (LaFrescat) and the alVoCat vocoder are
non-commercial only. Do not switch to a voice fine-tuned from `lessac` or
trained on non-commercial data without checking its model card first. The
Catalan model has no number or abbreviation expansion: spell those out in
the phrases.

Levels: active speech at about -23 dBFS RMS with peaks held at or below
-7 dBFS, a little under the dial tone (-20 dBFS RMS, -14 dBFS peak) and
about level with the status tones. The earpiece runs at 100 % volume against
a child's ear, so keep it there. Speech is slowed a little (length scale
1.2 English, 1.15 Spanish, 1.1 most others) and high-passed at 120 Hz for the small earpiece.

To change a sentence, edit its language's `prompts` in `LANGS` in the script
and run it with only the clips that changed (TTS output varies slightly between runs, so the others
would change too; listen to the result):

```
python3.12 -m venv ~/.venv-piper && ~/.venv-piper/bin/pip install piper-tts
~/.venv-piper/bin/python scripts/gen_prompts.py no_answer   # needs ffmpeg on PATH; no names = all
~/.venv-piper/bin/python scripts/gen_prompts.py --lang ca secret_start
~/.venv-kokoro/bin/python scripts/gen_prompts.py --lang fr      # fr, pt-br: pip install kokoro
~/.venv-vieneu/bin/python scripts/gen_prompts.py --lang vi      # vi: pip install vieneu
```

The German MLS voice babbles on prompts under seven words, even with low
noise settings, so the script speaks those after a carrier phrase and cuts
the carrier off at the comma pause (`synth_piper_carrier`). Takes vary:
Whisper-check or listen, and rerun a stem whose first word is clipped or
that still has a carrier word.

Another language: add its clips with `scripts/gen_prompts.py`, a
`PROMPT_LANG_*` value (append, the number is stored in NVS), a table row in
`prompts.c`, the files to both embed lists, an entry in `LANGS` in
`twilio/voice.js` and `k_assets` in `twilio_provision.c`, an option on the
setup page, and a bump of `APP_TW_PROGRAM_VERSION`. Each language costs about
1 MB of the app partition, which already fills the 16 MB flash: see the
build's size report before adding one.

`no_answer` also writes `twilio/no_answer.wav` (and `no_answer_ca.wav`,
`no_answer_es.wav` for the other languages), the same mastered clip as
8 kHz mono mu-law WAV (the call's codec, so Twilio does not transcode it),
which Twilio plays on the call when nobody picks up. Call audio reaches the
earpiece with no extra gain, so it is as loud as the phone's own copy.
Changing it (or `twilio/voice.js`) needs a bump of `APP_TW_PROGRAM_VERSION`
so set-up phones ask for **Run setup again**.

## Call flow

```
idle --press--> CALLING   DNS lookup of SIP_DOMAIN, INVITE (no auth)
                          <- 407 Proxy Authentication Required (or 401)
                          -> ACK, then INVITE again with Proxy-Authorization
                          <- 100 Trying
                RINGING   <- 180 Ringing or 183 Session Progress (SDP: start RTP, play ringback)
                IN_CALL   <- 200 OK (SDP) -> ACK, two-way audio
--press-->      ENDING    -> BYE (or CANCEL before the answer) <- 200 OK
                IDLE      silent again
```

Also handled: remote BYE (200 OK, back to idle), OPTIONS (200 OK), in-dialog
re-INVITE (200 OK with our SDP), 4xx/5xx/6xx finals (ACK, log, back to idle),
INVITE retransmission per Timer A (500 ms doubling, gives up after 32 s),
BYE/CANCEL retransmission (capped at 4 s, 32 s total), CANCEL deferred until
the first provisional response, a 200 that crosses our CANCEL (ACK then BYE),
digest auth with qop=auth or without qop, a 90 s no-answer timeout.

Incoming (since 0.9.0, the phone is the UAS):

```
idle --INVITE-->  checks    registered? (else dropped unanswered), X-Kidphone-Key
                            (else 403), caller on the phone's list (else 403),
                            app_incoming_check() (else 486), PCMU offered (else 488)
                INCOMING  -> 100 Trying, 180 Ringing; ringer, soft earpiece ring, light blinks fast
--answer-->               -> 200 OK (SDP, RTP starts), resent until the ACK
                IN_CALL   <- ACK, two-way audio
--press-->      ENDING    -> BYE <- 200 OK  (or the caller's BYE)
                IDLE      silent again
```

The caller's number comes from the `X-Kidphone-From` header (the user part
of the From URI if it is missing) and is matched, digits only, against the
contacts with `incoming` set and the extra list. While it rings: the
caller hanging up arrives as a CANCEL (487, back to idle; the page shows a
missed call), **Decline** on the setup page answers 603, and the phone's
own 75 s limit (`APP_SIP_INCOMING_RING_MS`, a backstop behind the
Function's 30 s `<Dial>` timeout) answers 480. A second INVITE while the
phone is busy gets 486, a retransmitted INVITE gets the last 180 or 200
again, and an in-dialog re-INVITE gets 200 with our SDP. All refusals for
"can't take a call now" are 486 on purpose: Twilio reports 480 as no
answer, 486 as busy, and the Function picks its sentence from that.

### NAT

The phone sits behind a home NAT. For outgoing calls it does not need to
register: the first INVITE carries the LAN address. Twilio's 407 echoes the top Via with `received=`
(public IP) and `rport=` (public port of the SIP socket); the retried INVITE
uses that public IP:port in Contact and the public IP in the SDP `c=` line.
The SDP `m=` line keeps the local RTP port (10000). RTP is symmetric: one
socket sends and receives, sending starts as soon as a 183 or 200 with SDP
arrives so the NAT pinhole opens, and Twilio latches onto the source of that
RTP. If media arrives from a different address than the SDP said, the phone
switches its sending to that address. During a call a CRLF keepalive goes to
the SIP server every 20 s so the remote BYE still gets through the NAT.

Incoming calls (0.9.0) need Twilio to reach the phone first, so while they
are on (at least one number may call in, the phone is set up and on WiFi)
the phone REGISTERs `sip:<user>@<SIP domain>` from the same UDP socket it
uses for calls (port 5060). Twilio's INVITE then comes back through the NAT
mapping that REGISTER opened. Details:

- Asks for `Expires: 600` (Twilio refuses less with 423 and cuts more to
  3600; a 423's `Min-Expires` raises the request) and refreshes at half of
  what Twilio grants. Digest auth (401) as for calls, with the same login.
- The Contact uses the public address and port from `received=` / `rport=`.
  The first REGISTER can only carry the LAN address; when the answer shows
  the public one, the phone registers again at once and lists the wrong
  binding with `;expires=0` in that same REGISTER.
- While registered and idle, a CRLF keepalive goes to the registrar every
  20 s (`APP_SIP_REG_KEEPALIVE_MS`), since home routers drop idle UDP
  mappings after 30 to 120 s.
- A failure retries after 30 s, doubling up to 10 minutes. A new local IP,
  a WiFi drop or a config change starts a fresh registration once the phone
  is idle; turning incoming calls off sends `Expires: 0` so Twilio stops
  ringing the phone.
- An INVITE that arrives while the phone is not registered is dropped with
  no answer.
- On answering, RTP starts toward the INVITE's SDP before the 200 OK goes
  out, so the phone's packets open the media path through the NAT.

Tested end to end on 2026-12-03 through one home router (a call in through
the router, the caller code, the ringer, answering by button). Other
routers have not been tried yet.

### Twilio side

- Account with an approved Primary Customer Profile (Trust Hub KYC), which is
  required before Twilio will sell a phone number. One US number as caller ID
  (about $1.15/month). Vietnam (or wherever the family is) must be enabled in
  Voice geographic permissions.
- A SIP Domain (`SIP_DOMAIN`) with a credential list containing
  `SIP_USER` / `SIP_PASSWORD`, used for **voice call authentication**, and
  since 0.9.0 also for **registration** (SIP Registration turned on, the
  same list mapped for registrations), so the phone can register while
  incoming calls are on.
- The domain's voice URL points at a Twilio Function, source in
  `twilio/voice.js`. For outgoing calls it dials the E.164 user part of the SIP To URI, but only
  if it is in the `ALLOWED` environment variable (comma separated), so leaked
  SIP credentials cannot run up toll calls (otherwise it says "Sorry, this
  phone can't call that number." and hangs up). `CALLER_ID` is the Twilio
  number. The `<Dial>` (timeout from the `X-Kidphone-Ring` header, 10 to 60 s, 30 s if missing) has the Function itself as its
  `action`, so Twilio asks it again when the dial ends, with
  `DialCallStatus`, while the phone's leg is still up:
  - `no-answer` or `busy` (declined): `<Play>` the public asset
    `https://<env domain>/no-answer.wav` (or `-ca` / `-es`, see the language
    header below; "They didn't answer the phone.",
    the phone's own Piper voice, 8 kHz mu-law WAV made by
    `scripts/gen_prompts.py`), `<Pause length="4">`, `<Hangup>`. The pause
    keeps the call past `APP_SHORT_CALL_MS` (5 s) so the phone does not add
    its "can't make calls" sentence; change both together. `canceled` (the
    phone hung up while ringing) gets the same answer, which Twilio ignores.
  - `failed` (Geo permissions, trial account, bad number): `<Hangup>` at
    once. The phone sees a call cut off within 5 s and says "The phone can't
    make calls right now. Ask a grown-up to check the phone."
  - `completed`: `<Hangup>`.
- **Do not use `answerOnBridge`.** With it, Twilio sends early media (183)
  and then a 200 OK, and behind a home NAT all audio stopped at the answer.
  Without it the media stream only starts at the 200 OK and works in both
  directions. The phone plays its own ringback meanwhile.
- `TEST_MODE=echo` makes the function answer the phone itself: it speaks,
  records 8 s, and plays the recording back. That tests both audio directions
  with no second phone. Set it back to `off` afterwards (environment variable
  changes need a redeploy).
- The phone sends `INVITE sip:<contact number>@<SIP domain>`, so the user
  part is the E.164 number. Every INVITE also carries
  `X-Kidphone-Lang: en|ca|es` (the prompt language, `APP_SIP_LANG_HEADER`).
  Twilio hands custom `X-` headers to the Function as
  `event['SipHeader_X-Kidphone-Lang']`; `voice.js` looks it up without
  regard to case and treats a missing or unknown value as English. The
  `<Dial>` action request does not repeat SIP headers, so the action URL
  carries the language on as `/voice?lang=ca` (Functions merge query
  parameters into `event`). The language picks the no-answer asset
  (`/no-answer-ca.wav`, `/no-answer-es.wav`) and the `<Say>` text and
  `language` (`ca-ES`, `es-ES`) of the fallback lines; echo test mode stays
  English. A call program older than 0.7.0 ignores the header (English).
- **Incoming calls** (0.9.0): the Twilio number's voice URL points at the
  same Function. A request that does not come from the SIP domain takes the
  incoming path. The caller must be a valid E.164 number, not one of
  Twilio's stand-ins for a withheld number, not the phone's own number, and
  in `INCOMING` or `INCOMING_EXTRA`; anyone else gets `<Reject>` (never
  answered, so it costs nothing). With `CALLER_CODE` set, a listed caller
  first gets a `<Gather>` ("Please type your code for the kid phone.", up
  to 10 s, three tries; no input counts as a wrong try). Then
  `<Dial callerId="<caller>" timeout="30"><Sip>sip:SIP_USER@SIP_DOMAIN?X-Kidphone-From=<caller>&X-Kidphone-Key=<PHONE_KEY></Sip></Dial>`,
  again without `answerOnBridge`, so Twilio plays the ringing to the caller.
  Twilio turns the two URI parameters into SIP headers on the INVITE to the
  phone. The Dial's action (`/voice?leg=in`) says, in English only for now:
  "Nobody answered the kid phone. Please try again later." on `no-answer`;
  "The kid phone can't take a call right now. Please try again later." on
  `busy` (the phone's 486) or `failed` (phone offline, or it answered 403);
  nothing on a 603 (declined on the setup page). After a correct code the
  caller is checked against the lists again before the Dial.
- All of the above except buying the number, KYC and geo permissions is now
  done by the phone itself (see Twilio provisioning).

## Reading the log

Good boot (abridged):

```
I main: kid_phone: button places a SIP call
I config: config: wifi set, twilio provisioned
I config: contact 0: ...1234, schedule off (always available)
I improv: Improv Serial ready on UART0
I setup: setup page: http://kidphone.local/ (port 80)
I wifi: scan: 9 access points, 1 of 2 saved networks in range ("Home" -48 dBm)
I wifi: connecting to "Home" ...
I rtp: media socket on UDP port 10000
I sip: SIP UA ready: UDP port 5060 (account read from config at each call; registers only while incoming calls are on)
I usb_audio: ==== EARPIECE READY ====
I audio: engine: mic yes, earpiece yes, telephone path ready, wideband direct copy
I wifi: WIFI UP: ip 192.168.x.y, gw 192.168.x.1
I wifi: connected to "Home"
(no audio mode change: idle stays D, silence; with APP_IDLE_DIAL_TONE 1 it
 goes NOWIFI -> C, or SETUP if Twilio is not set up)
```

A call:

```
I main: BUTTON 0: call Grandma
I sip: calling ...1234 as kidphone-a1b2c3@<SIP_DOMAIN>
I sip: SIP server <SIP_DOMAIN> -> 54.x.x.x:5060, local 192.168.x.y:5060
I sip: CALL STATE IDLE -> CALLING (contact 0)
I sip: SIP >> INVITE sip:+1*******1234@<SIP_DOMAIN> SIP/2.0
I sip: SIP << SIP/2.0 407 Proxy Authentication Required
I sip: NAT: public address 1.2.3.4, SIP port 61234 (local 192.168.x.y:5060); used in Contact and SDP c=
I sip: SIP >> ACK ...
I sip: proxy challenge: realm "sip.twilio.com", qop auth
I sip: SIP >> INVITE ...              (Proxy-Authorization: <redacted>)
I sip: SIP << SIP/2.0 100 Trying
I sip: SIP << SIP/2.0 183 Session Progress
I sip: CALL STATE CALLING -> RINGING (183 session progress)
I sip: early media: remote media 168.86.x.x:1xxxx, PCMU
I rtp: first RTP packet out, ssrc ...
I rtp: first RTP packet in, ssrc ..., 160 byte payload
I sip: SIP << SIP/2.0 200 OK
I sip: dialog: remote target sip:..., 1 route(s)
I sip: CALL STATE RINGING -> IN_CALL (200 OK)
I rtp: rtp 5s: tx 250 pkts (err 0, audio overflow 0) | rx 250 pkts, lost 0, late 0, dup 0, other 0 | jb depth 3, underruns 0, overflow drops 0
I main: BUTTON 0: hang up (state IN_CALL)
I sip: CALL STATE IN_CALL -> ENDING (button)
I sip: SIP >> BYE ...
I sip: SIP << SIP/2.0 200 OK
I sip: CALL STATE ENDING -> IDLE (BYE accepted)
```

An incoming call (abridged, incoming calls on):

```
I sip: registering kidphone-a1b2c3@<SIP_DOMAIN> (incoming calls)
I sip: registered kidphone-a1b2c3@<SIP_DOMAIN> for 600 s, Contact 1.2.3.4:61234
...
I sip: SIP << INVITE sip:kidphone-a1b2c3@... SIP/2.0
I sip: CALL STATE IDLE -> INCOMING (Grandma calling, contact)
I sip: SIP >> SIP/2.0 180 Ringing
I main: BUTTON 0: answer Grandma
I sip: incoming call answered, waiting for the ACK
```

Every SIP message's first line is logged as `SIP >>` (sent) or `SIP <<`
(received). With `APP_SIP_LOG_FULL 1` in `app_config.h` (default 0) the full
message follows, indented; at 0 the full dumps are DEBUG only. Authorization header values are always redacted and the
destination number is masked. Retransmissions log one line with
`(retransmit)`.

RTP stats every 5 s during a call: `tx` should be about 250 (50 packets/s),
`rx` the same once media flows, `lost` / `late` near 0, `jb depth` around 3
(the prime level, 60 ms), `underruns` 0 in steady state.

Audio stats every 5 s (all states):

```
I audio: stats 5s: mode CALL | mic 48000Hz/2ch/16b earpiece 48000Hz/2ch/16b | in 240000 out 240000 frames | underruns 0 overruns 0 txfail 0 | mic peak 812 (-32.1 dBFS) | jitter buf 960
```

Failure signs:

- `wifi: could not connect to "X" (reason N, wrong password?)`: that saved
  network refused the password (or timed out); the next one is tried. The
  setup page shows the same under that network and in **Recent connection
  attempts**, no serial needed.
- `wifi: scan: ... 0 of N saved networks in range` then `no saved network
  could be joined, scanning again in 10 s`: none of the saved networks is
  here; it rescans after 10, 20, 40, then every 60 s, forever.
- `sip: ... WiFi lost during the call` / `network changed during the call`:
  the call was ended locally because its network went away.
- `BUTTON n: no WiFi yet, cannot call`: pressed before `WIFI UP`.
- `BUTTON n: not set up yet`: Twilio provisioning has not run.
- `BUTTON n: ... outside their available hours`: schedule says no (busy tone).
- `schedule: clock not synced yet`: NTP not reached; schedules are ignored
  until it is.
- `DNS lookup of ... failed`: WiFi up but no DNS/internet.
- `no response to INVITE (Timer B)`: nothing came back in 32 s (UDP 5060
  blocked, wrong domain).
- `authentication failed` / `403 after digest auth`: the login was rejected
  (run setup again, which sets a fresh password), or another credential list
  on the domain holds the same username.
- `call result: ...`: the same plain-language text the page shows.
- `registration failed (<reason>, SIP <code>), retry in N s`: incoming calls
  cannot reach the phone. 401 / 403 / 404 usually mean a phone set up
  before 0.9.0 (press **Run setup again**); `no response to REGISTER` means
  Twilio could not be reached. The Status card shows the same.
- `incoming INVITE while not registered, dropped`: an INVITE arrived
  outside a registration (not from Twilio's call program, or in the moment
  a registration was being renewed).
- `incoming call refused: no key in the INVITE, 403` / `wrong key in the
  INVITE, 403`: the call did not come through the call program, or the
  phone and Twilio disagree on the key (press **Run setup again**).
- `incoming call from ...1234: not on the phone's incoming list, 403`: the
  phone and Twilio's `INCOMING` lists are out of step (press **Save**, or
  **Run setup again**).
- `incoming call from <name> refused (<why>): 486`: bedtime, no handset, or
  the phone was busy; the caller hears "can't take a call right now".

What the page says after a failed call (raw SIP status in small text):

| Where it fails | Page message |
|---|---|
| 403 to the INVITE that carried Proxy-Authorization, or 401/407 twice | Twilio rejected the phone's login. Run setup again. |
| 404 | Twilio did not find the phone's setup (SIP domain). Run setup again. |
| 480 / 486 / 600 / 603 | No answer or busy. |
| answered, then Twilio's BYE within 5 s | Twilio could not reach this number. Check Geo permissions for that country, and on a trial account only verified numbers can be called. |
| DNS, no WiFi, no response | The phone could not reach Twilio. Check the WiFi and the internet connection. |

Geo permission and trial-account blocks happen inside the Function's Dial,
after the SIP leg is answered, which is why they show up as a short call.
(A grandparent who declines the call no longer reads the same: the Function then says "They didn't answer the phone." and keeps the call past 5 s.)
- RTP `rx 0 pkts` while IN_CALL: no media back (NAT/latching problem); check
  `NAT:` and `remote media` lines.
- Handset failures (`no handset connected`, `no usable format`, `stream start
  failed`) are as in stage 1; see the USB descriptor dump.

## Known issues and bring-up findings (2026-10-10)

- **DHCP (resolved):** on 2026-10-10 the bench Tenda router stopped answering
  DHCP DISCOVERs from the board entirely (lwIP DHCP debug showed DISCOVERs
  going out and no OFFER ever arriving, even with a different MAC). Power
  cycling the router fixed it with stock firmware settings. If a board
  associates but never gets an IP, restart the router first. The optional
  `WIFI_STATIC_IP` / `WIFI_STATIC_GW` override in `secrets.h` remains for
  debugging.
- The AB17X handset's configuration descriptor is larger than 256 bytes:
  `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=1024` (in `sdkconfig.defaults`).
- Its earpiece isochronous OUT endpoint has MPS 384, which none of the IDF
  FIFO bias presets allow. `usb_audio.c` sets a custom split of the 200-line
  FIFO: RX 88 lines (mic), periodic TX 96 (earpiece), non-periodic TX 16.
- In idle modes the mic is not drained, so the audio stats show about 500
  mic overruns per 5 s. Harmless.
- **XMC D-series flash boot loop (fixed in 0.7.1, 2026-11-04):** some
  N16R8 clone boards carry XMC D-series flash (RDID vendor 0x46, SFDP
  manufacturer 0x20). The stock ESP-IDF 5.5.3 bootloader runs the XM25QHxxC
  startup flow on them, rejects the chip and reboots forever, so the board
  never reaches Improv WiFi (solid red + green lights). Serial shows
  `XMC flash startup fail` / `failed when running XMC startup flow, reboot!`.
  `scripts/patch_xmc_bootloader.py` (a `pre:` extra script in
  `platformio.ini`) patches the framework's `is_xmc_chip_strict()` in place
  with the ESP-IDF master check (0x46 = XMC, no startup flow needed) before
  every build; it is idempotent and fails the build if the source no longer
  matches. Do NOT set `CONFIG_BOOTLOADER_FLASH_XMC_SUPPORT=n` instead: that
  branch rejects every 0x20 chip and would break boards with older XMC
  flash. Drop the script once the bundled ESP-IDF carries the upstream fix
  (the script then reports "already accepts" and does nothing). Read a
  board's flash ID with esptool-js (espressif.github.io/esptool-js) or
  `esptool.py flash_id`.
- **XMC 0x2070xx flash boot loop (fixed in 0.8.1, 2026-11-09, GitHub #3):**
  another N16R8 clone flash chip (RDID `20 70 18`) gives the same
  `XMC flash startup fail` loop. `is_xmc_chip_strict()` only knows mfid
  0x40/0x41/0x50; `scripts/patch_xmc_bootloader.py` now also accepts mfid
  0x70 (cpid 0x15 to 0x19), which skips the startup flow.
- **SPACETOUCH handset (12d1:3a07) earpiece never started (fixed in 0.8.1,
  2026-11-09, GitHub #1 and #2):** the handset from the guide's parts link.
  After the mic opened, a log-only GET_CUR mute went to its feature unit,
  which has no mute control. The chip never answers instead of stalling, the
  control transfer times out, EP0 never recovers, and the earpiece's
  SET_INTERFACE then fails ("Unable to set Interface alternate"), so calls
  were silent although the dashboard said "Plugged in". The read is gone.
  Never send a GET to a control the descriptor doesn't advertise
  (`usb_host_uac` 1.5.0 checks the mute map on SET but not on GET).
- **Number changes failed with HTTP 409 (fixed in 0.7.2, 2026-11-05):**
  after the first setup, every change to a phone number failed with
  "Deploying the call program (HTTP 409, Twilio error 20409) Environment
  already has requested deployment", with the key and with the Auth Token
  alike (names, bedtime and call length were not affected). The numbers
  update set `ALLOWED` and then redeployed the build that was already live,
  which Twilio refuses. It now deploys a copy of the live build (see
  "Numbers-only update"). A phone set up before 0.7.2 asks for the Auth Token
  once at its first number change after the update, since its stored key may
  not create builds; that run stores a key with the new policy.
- Bring-up logging is off by default: `APP_SIP_LOG_FULL 0`, and the USB host
  debug tags plus the HPRT port probe are behind `APP_USB_DEBUG` (default 0).

## Layout

```
src/main.c            app entry, button task (contact buttons: call / hang up / answer an incoming call / secret long press or dedicated / press runs and the emergency override; applies pin changes live; BOOT: test modes / factory reset), factory reset, effective audio mode, app_incoming_check (may an incoming call ring now)
src/pins.c/.h         button, light and ringer pins: assignable list, defaults, validation, GPIO setup
src/contact_leds.c/.h one light per contact (available / off / blinking while called or recording a secret / fast while that person calls the phone)
src/ringer.c/.h       ringer speaker for incoming calls: LEDC square wave warble on the ringer pin, volume through the duty cycle, test ring
src/secret.c/.h       secret messages: recording steps, mic to PSRAM at 16 kHz, the one queued secret, send task with retries
src/smtp.c/.h         SMTP client (465 TLS or 587 STARTTLS, mbedtls + certificate bundle, AUTH PLAIN / LOGIN)
src/mime.c/.h         email writer: multipart, base64 streamed from the buffer, RFC 2047 headers (host-testable)
src/wav.c/.h          WAV header and the level boost (host-testable)
src/schedule.c/.h     SNTP, per-contact availability evaluation
src/tz_posix.c/.h     POSIX TZ rule math (no global TZ, host-testable)
src/config_store.c/.h runtime config in NVS (WiFi networks and migration, SIP account, contacts and schedules, incoming callers, caller code, phone key, ringer), secrets.h seeding
src/improv.c/.h       Improv Serial on UART0 (WiFi from the browser flasher)
src/setup_server.c/.h setup web page + JSON API, mDNS kidphone.local
src/setup_page.html   the setup page (embedded in flash)
src/twilio_provision.c/.h Twilio self-provisioning task
src/status_led.c/.h   onboard WS2812 status light (white flashes while an incoming call rings)
src/wifi.c/.h         WiFi manager: up to 5 saved networks, strongest visible first, backoff, scan, Improv try
src/sip.c/.h          minimal SIP UA over UDP: INVITE + digest auth, CANCEL, BYE, NAT handling, call state; REGISTER and incoming calls (UAS: key and caller checks, ringing, answer)
src/rtp.c/.h          PCMU RTP sender/receiver tasks, jitter buffer, stream buffer to the audio task
src/usb_audio.c/.h    USB host + UAC driver: hot-plug, descriptor log, format choice, volume/mute
src/audio_engine.c/.h audio task (core 1): mic jitter ring, modes A-D and CALL, prompt playback, emergency tone, incoming ring, stats
src/prompts.c/.h      spoken prompt tables (one per language), language setting and play requests (clips embedded from src/prompts/)
src/prompts/*.pcm     the spoken prompts, 16 kHz mono s16le, made by scripts/gen_prompts.py (<name>.pcm English, <name>_<lang>.pcm the others)
src/app_config.h      all tunables (assignable and default button and LED GPIOs, block size, volumes, buffers, SIP/RTP ports and timers)
src/secrets.h         optional developer override (gitignored; template secrets.h.example)
twilio/voice.js       Twilio Function behind the SIP Domain and the Twilio number's voice URL (outgoing allowlist, echo test, no-answer sentence in the INVITE's language; incoming caller lists, caller code, Dial to the phone's registration); embedded and uploaded by provisioning
twilio/no_answer*.wav "They didn't answer the phone." for Twilio's <Play> in every prompt language (no_answer.wav English, no_answer_<lang>.wav the others; 8 kHz mu-law, about 17 KB each, made by scripts/gen_prompts.py); embedded and uploaded as public assets
scripts/gen_prompts.py regenerates src/prompts/*.pcm (and twilio/no_answer.wav) with Piper TTS (offline, developer only); pass clip names to regenerate only those
web/                  browser flasher page + ESP Web Tools manifest (scripts/build_web_bin.sh builds the image)
components/g711/      G.711 mu-law encode/decode (reusable, pure functions)
components/resampler/ integer-ratio FIR decimator/interpolator (reusable)
```

## Web installer

`web/` is a static one-click installer page built on ESP Web Tools
(`esp-web-tools@10.2.1`, loaded from unpkg; no other third-party requests).
`scripts/build_web_bin.sh` merges bootloader (0x0), partition table (0x8000),
otadata (only if `partitions.csv` has one) and the app (offset read from
`partitions.csv`, currently 0x10000) into `web/firmware/kid_phone.bin`, with
flash mode/freq/size read from `sdkconfig.esp32s3` (dio, 80m, 16MB), and
writes the version into `web/manifest.json`.

```sh
scripts/build_web_bin.sh                    # merge the existing build
scripts/build_web_bin.sh --build            # pio run first, then merge
scripts/build_web_bin.sh --version 0.4.0    # set the manifest version
```

Updating a phone from the browser: the merged image runs from offset 0
through the end of the app, and `esptool merge_bin` fills the gap between
the partition table and the app (0x9000 to 0x10000, `nvs` and `phy_init`)
with 0xFF. So a browser install always erases the saved settings (WiFi comes
back through Improv, the rest needs the setup page again), whether or not
the erase option is ticked. That was already so before 0.7.0; the larger app
partition in 0.7.0 needs nothing extra, since the image carries the new
partition table. To keep settings, update over USB with `pio run -t upload`
instead. The 0.7.0 image is about twice the size of 0.6.0's (about 4.7 MB),
so the browser install takes longer.

`web/firmware/*.bin` is gitignored on purpose: the image contains whatever
`src/secrets.h` held at build time (WiFi and SIP credentials). Only publish
an image built with empty secrets, where WiFi comes from Improv Serial and
Twilio from the phone's setup page. Deploy by uploading `web/` including the
`.bin`.

Local preview (Web Serial needs https or localhost):

```sh
python3 -m http.server -d web 8000
# then open http://localhost:8000 in Chrome or Edge
```
