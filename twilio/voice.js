// kid_phone: voice URL of the SIP Domain and of the Twilio phone number.
//
// Outgoing (the phone calls someone): a request from the phone's SIP domain.
// Dials the E.164 number in the SIP To user part, only if it is on the
// ALLOWED list (blocks toll fraud).
// TEST_MODE=echo answers the device directly: say, record 8 s, play back.
//
// Incoming (someone dials the Twilio number): any request that is not from
// the SIP domain. Only a caller whose number is in INCOMING (contacts with
// "Allow incoming calls" ticked) or INCOMING_EXTRA (numbers with no button),
// both comma separated E.164, is put through: <Dial><Sip> to the phone's
// registered login sip:SIP_USER@SIP_DOMAIN, with the caller's number as
// caller ID and in the SIP header X-Kidphone-From, so the phone can blink
// that person's light, and the phone's key (PHONE_KEY, set by a full setup
// and kept by the phone too) in X-Kidphone-Key. The phone answers 403 to any
// INVITE without the right key: its UDP port is reachable from the internet
// once it registers, and only this function knows the key, so nobody can
// ring it as a listed caller by sending an INVITE of their own. Everyone
// else, and callers who withhold their number, get <Reject>: the call is
// never answered, so it costs nothing. The two
// lists are separate variables because one list with every slot used could
// pass Twilio's 450 character limit for a variable value. An empty list is
// set as "none" (no E.164 entry), since a variable needs a value.
//
// Caller code (CALLER_CODE, 4 to 8 digits, "none" = no code): caller ID can
// be faked, so the parent can ask listed callers to type a code first. Then
// a listed caller is answered with <Gather> asking for it, which posts back
// here with ?leg=code&try=<wrong tries so far>. Only a request on that leg
// whose Digits equal the code, from a caller who is still listed, is put
// through, with the same <Dial><Sip> as without a code. Wrong or no input
// asks again; the third wrong try says goodbye and hangs up. Strangers are
// still rejected before anything answers. The code and the digits typed are
// never logged. No code: the call is put through at once, as before.
//
// Legs of an incoming call, told apart by ?leg=: none (the call itself),
// "code" (the Gather's answer) and "in" (the Dial's action). Any request
// with DialCallStatus is a Dial's action and never dials again. Requests
// from the SIP domain take the outgoing path whatever their query says.
//
// The outgoing <Dial> posts back here when it ends (DialCallStatus set). If nobody
// picked up, the phone's leg is still open, so the child hears the asset
// /no-answer.wav (the phone's own voice, twilio/no_answer.wav, uploaded by
// provisioning in the same build as this function) before Twilio hangs up.
//
// Language: the phone names its prompt language in the INVITE header
// X-Kidphone-Lang ("en", "ca", "es", "fr", "it", "nl", "de", "vi", "pt-br";
// APP_SIP_LANG_HEADER in src/app_config.h), which Twilio passes as
// event['SipHeader_X-Kidphone-Lang'].
// The Dial action URL carries it on as ?lang=, since the action request does
// not repeat the SIP headers. Missing or unknown = English.
const LANG_HEADER = 'X-Kidphone-Lang';
// Ring time: the phone sends the parent's setting (10 to 60 s) in
// X-Kidphone-Ring (APP_SIP_RING_HEADER, APP_RING_S_LO/HI in
// src/app_config.h). Older phones send none: 30 s, as before.
const RING_HEADER = 'X-Kidphone-Ring';
const RING_DEFAULT_S = 30;
const RING_MIN_S = 10;
const RING_MAX_S = 60;
const LANGS = {
  en: {
    asset: '/no-answer.wav',
    say: 'en-US',
    noAnswer: "They didn't answer the phone.",
    cantCall: "Sorry, this phone can't call that number.",
  },
  ca: {
    asset: '/no-answer-ca.wav',
    say: 'ca-ES',
    noAnswer: 'No han agafat el telèfon.',
    cantCall: 'Ho sento, aquest telèfon no pot trucar a aquest número.',
  },
  es: {
    asset: '/no-answer-es.wav',
    say: 'es-ES',
    noAnswer: 'No han contestado al teléfono.',
    cantCall: 'Lo siento, este teléfono no puede llamar a ese número.',
  },
  fr: {
    asset: '/no-answer-fr.wav',
    say: 'fr-FR',
    noAnswer: "Personne n'a répondu au téléphone.",
    cantCall: 'Désolé, ce téléphone ne peut pas appeler ce numéro.',
  },
  it: {
    asset: '/no-answer-it.wav',
    say: 'it-IT',
    noAnswer: 'Non hanno risposto al telefono.',
    cantCall: 'Mi dispiace, questo telefono non può chiamare questo numero.',
  },
  nl: {
    asset: '/no-answer-nl.wav',
    say: 'nl-NL',
    noAnswer: 'Ze hebben de telefoon niet opgenomen.',
    cantCall: 'Sorry, deze telefoon kan dit nummer niet bellen.',
  },
  de: {
    asset: '/no-answer-de.wav',
    say: 'de-DE',
    noAnswer: 'Sie sind nicht ans Telefon gegangen.',
    cantCall: 'Entschuldigung, dieses Telefon kann diese Nummer nicht anrufen.',
  },
  vi: {
    asset: '/no-answer-vi.wav',
    say: 'vi-VN',
    noAnswer: 'Không ai nghe máy cả.',
    cantCall: 'Xin lỗi, điện thoại này không gọi được số này.',
  },
  'pt-br': {
    asset: '/no-answer-pt-br.wav',
    say: 'pt-BR',
    noAnswer: 'Ninguém atendeu o telefone.',
    cantCall: 'Desculpe, este telefone não pode ligar para esse número.',
  },
};
// Silence after the clip, so the phone sees the call last longer than
// APP_SHORT_CALL_MS (5 s, src/app_config.h) even when the callee declines at
// once (clip 2.1 s + 4 s). A shorter call reads as a Twilio block on the
// phone, which then says "The phone can't make calls right now".
const NO_ANSWER_PAUSE_S = 4;

// Incoming calls: how long the phone rings before the caller hears that
// nobody answered. The phone's own ring limit is shorter or equal.
const INCOMING_RING_S = 30;
const FROM_HEADER = 'X-Kidphone-From';
// APP_SIP_KEY_HEADER in src/app_config.h. Never logged here either.
const KEY_HEADER = 'X-Kidphone-Key';
const E164 = /^\+[1-9]\d{7,14}$/;
// Twilio's stand-ins for a withheld caller ID (anonymous, unknown,
// restricted, blocked). They look like numbers, so they are refused by name.
const WITHHELD = new Set(['+266696687', '+86282452253', '+7378742833', '+2562533']);
const INCOMING_SAY = {
  noAnswer: 'Nobody answered the kid phone. Please try again later.',
  busy: "The kid phone can't take a call right now. Please try again later.",
  askCode: 'Please type your code for the kid phone.',
  wrongCode: 'That code was not right.',
  goodbye: 'Goodbye.',
};
// Caller code: what CALLER_CODE may hold, how long the Gather waits for the
// first and each next digit, and how many wrong tries end the call.
const CODE_RE = /^\d{4,8}$/;
const CODE_TIMEOUT_S = 10;
const CODE_TRIES = 3;

// Comma separated E.164 list from an environment variable; anything else
// ("none", stray spaces) is dropped.
function numberList(value) {
  return String(value || '')
    .split(',')
    .map((s) => s.trim())
    .filter((s) => E164.test(s));
}

// A request from the phone itself (its SIP domain), or the Dial action of
// one. Those never take the incoming path, so the phone can never be offered
// its own call and nothing outside can pose as an outgoing call.
function fromPhone(event) {
  return Boolean(event.SipDomainSid || event.SipDomain) || /^sip:/i.test(String(event.From || '')) ||
    /^sip:/i.test(String(event.To || ''));
}

function masked(num) {
  const s = String(num || '');
  return s.length > 4 ? '...' + s.slice(-4) : s || '(none)';
}

// CALLER_CODE: '' when there is none ("none", empty or missing, as on a
// deployment from before the code), the code when it is 4 to 8 digits, and
// null when it is anything else (refuse rather than let callers through
// without the code the parent set).
function callerCode(context) {
  const v = String(context.CALLER_CODE || '').trim();
  if (!v || v === 'none') return '';
  return CODE_RE.test(v) ? v : null;
}

// The listed caller of this request, with where to put them through, or
// null (logged) if they may not call the phone. Checked again on every leg,
// so a list changed during the call counts at once.
function listedCaller(context, event) {
  const from = String(event.From || '').trim();
  const allowed = numberList(context.INCOMING).concat(numberList(context.INCOMING_EXTRA));
  const user = String(context.SIP_USER || '').trim();
  const domain = String(context.SIP_DOMAIN || '').trim();
  const key = String(context.PHONE_KEY || '').trim();
  // The phone's own number calling in (a contact set to the Twilio number
  // itself) would loop: refused like a stranger.
  const own = from === String(context.CALLER_ID || '').trim();
  if (!E164.test(from) || WITHHELD.has(from) || own || !allowed.includes(from) || !user || !domain) {
    console.log('kid_phone incoming refused', masked(from), own ? 'own number' : '');
    return null;
  }
  // No key (a deployment that predates it): the phone would refuse the
  // INVITE anyway, so refuse here and say why in the log.
  if (!key) {
    console.log('kid_phone incoming refused', masked(from), 'no PHONE_KEY, run setup again');
    return null;
  }
  return { from: from, user: user, domain: domain, key: key };
}

// Put a listed caller through to the phone.
function dialPhone(twiml, who, base) {
  console.log('kid_phone incoming', masked(who.from), '->', who.user);
  // No answerOnBridge, as for outgoing calls: Twilio answers the caller at
  // once and plays the ringing, so the Say after the Dial can always be
  // heard. Custom SIP headers ride on the <Sip> URI as parameters (x- prefix).
  const dial = twiml.dial({
    callerId: who.from,
    timeout: INCOMING_RING_S,
    action: base + '/voice?leg=in',
    method: 'POST',
  });
  dial.sip('sip:' + who.user + '@' + who.domain + '?' + FROM_HEADER + '=' + encodeURIComponent(who.from) + '&' +
    KEY_HEADER + '=' + encodeURIComponent(who.key));
}

// Ask for the code; tries = wrong tries so far. With no input at all the
// Gather ends without posting, so the Redirect after it posts the same leg
// with no Digits, which counts as a wrong try.
function askCode(twiml, code, tries, base) {
  const action = base + '/voice?leg=code&try=' + tries;
  const gather = twiml.gather({
    input: 'dtmf',
    numDigits: code.length,
    timeout: CODE_TIMEOUT_S,
    action: action,
    method: 'POST',
  });
  gather.say({ language: 'en-US' }, INCOMING_SAY.askCode);
  twiml.redirect({ method: 'POST' }, action);
}

// Equal length strings, compared without stopping at the first difference.
function sameDigits(a, b) {
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) {
    diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  }
  return diff === 0;
}

// Someone dialed the Twilio number (no leg), typed the code (?leg=code) or
// the Dial to the phone ended (?leg=in). Requests from the SIP domain never
// get here, so none of these can be mistaken for an outgoing call, and the
// outgoing path never reads ?leg=.
function incoming(context, event, base) {
  const twiml = new Twilio.twiml.VoiceResponse();
  const leg = String(event.leg || '');
  if (leg === 'in' || event.DialCallStatus) {
    // completed: a normal call that is over. canceled: the caller hung up
    // while it rang; Twilio ignores this answer. no-answer: it rang out
    // (the <Dial> timeout, or the phone's own ring limit, a 480). busy: the
    // phone answered 486 Busy Here, which it does whenever it can't take a
    // call right now (bedtime, clock not synced yet with a bedtime set, no
    // handset, a prompt, test mode, a secret message or an emergency call
    // starting). failed: the phone is offline or refused the INVITE (403:
    // key or caller list out of step, run setup again). 603 Decline is the
    // parent declining on the setup page: hang up without a word, the
    // parent chose not to take it. The SIP code is checked first, since
    // Twilio's mapping of 603 to a DialCallStatus is not documented.
    const st = String(event.DialCallStatus || '');
    const code = String(event.DialSipResponseCode || '');
    console.log('kid_phone incoming ended', st, code, event.DialCallDuration || '');
    if (code === '603') {
      // declined from the setup page: nothing to say
    } else if (st === 'no-answer') {
      twiml.say({ language: 'en-US' }, INCOMING_SAY.noAnswer);
    } else if (st === 'busy' || st === 'failed') {
      twiml.say({ language: 'en-US' }, INCOMING_SAY.busy);
    }
    twiml.hangup();
    return twiml;
  }
  if (leg !== '' && leg !== 'code') {
    console.log('kid_phone incoming refused, unknown leg');
    twiml.hangup();
    return twiml;
  }
  const who = listedCaller(context, event);
  const code = callerCode(context);
  if (who && code === null) {
    console.log('kid_phone incoming refused', masked(who.from), 'CALLER_CODE not usable, run setup again');
  }
  if (leg === '') {
    // The call itself, not answered yet: a refusal costs nothing.
    if (!who || code === null) {
      twiml.reject();
    } else if (code) {
      console.log('kid_phone incoming', masked(who.from), 'asked for the code');
      askCode(twiml, code, 0, base);
    } else {
      dialPhone(twiml, who, base);
    }
    return twiml;
  }
  // leg=code: the Gather answered the call. Still listed, and the right
  // Digits in this very request, or no Dial. A code removed meanwhile
  // means none is needed any more.
  if (!who || code === null) {
    twiml.hangup();
    return twiml;
  }
  if (!code || sameDigits(String(event.Digits || ''), code)) {
    dialPhone(twiml, who, base);
    return twiml;
  }
  // try= is only ever 0..CODE_TRIES-1 as written here; anything else ends
  // the call.
  const t = String(event.try || '');
  const tries = (/^\d$/.test(t) ? Math.min(Number(t), CODE_TRIES) : CODE_TRIES) + 1;
  console.log('kid_phone incoming', masked(who.from), 'wrong code, try', Math.min(tries, CODE_TRIES), 'of',
    CODE_TRIES);
  twiml.say({ language: 'en-US' }, INCOMING_SAY.wrongCode);
  if (tries >= CODE_TRIES) {
    twiml.say({ language: 'en-US' }, INCOMING_SAY.goodbye);
    twiml.hangup();
    return twiml;
  }
  askCode(twiml, code, tries, base);
  return twiml;
}

// ?lang= on the action request, else the SIP header (looked up without
// regard to case), else English.
function langOf(event) {
  let code = event.lang;
  if (!code) {
    code = sipHeader(event, LANG_HEADER);
  }
  code = String(code || '').trim().toLowerCase();
  return Object.prototype.hasOwnProperty.call(LANGS, code) ? code : 'en';
}

function sipHeader(event, name) {
  const want = ('SipHeader_' + name).toLowerCase();
  const key = Object.keys(event).find((k) => k.toLowerCase() === want);
  return key ? event[key] : '';
}

function ringOf(event) {
  const n = parseInt(String(sipHeader(event, RING_HEADER) || ''), 10);
  if (!Number.isFinite(n)) return RING_DEFAULT_S;
  return Math.min(RING_MAX_S, Math.max(RING_MIN_S, n));
}

exports.handler = function (context, event, callback) {
  const base = context.DOMAIN_NAME ? 'https://' + context.DOMAIN_NAME : '';
  if (!fromPhone(event)) {
    return callback(null, incoming(context, event, base));
  }
  const twiml = new Twilio.twiml.VoiceResponse();
  if (context.TEST_MODE === 'echo') {
    if (event.RecordingUrl) {
      twiml.say('Here is what I heard.');
      twiml.play(event.RecordingUrl);
      twiml.say('End of test. Goodbye.');
      twiml.hangup();
    } else {
      twiml.say('Echo test. This is Twilio talking to the handset. Speak after the beep.');
      twiml.record({ maxLength: 8, playBeep: true, timeout: 0, trim: 'do-not-trim' });
    }
    return callback(null, twiml);
  }
  const lang = langOf(event);
  const L = LANGS[lang];
  if (event.DialCallStatus) {
    // The <Dial> below ended. completed / answered: a normal call that is
    // over. failed: Twilio could not place it (Geo permissions, trial
    // account, bad number): hang up at once, so the phone sees a short call
    // and says its own "can't make calls, ask a grown-up" sentence.
    // no-answer / busy (declined): tell the child. canceled: the phone hung
    // up while ringing; Twilio ignores this answer.
    const st = event.DialCallStatus;
    console.log('kid_phone dial ended', st, event.DialCallDuration || '', lang);
    if (st === 'no-answer' || st === 'busy' || st === 'canceled') {
      if (base) {
        twiml.play(base + L.asset);
      } else {
        twiml.say({ language: L.say }, L.noAnswer);
      }
      twiml.pause({ length: NO_ANSWER_PAUSE_S });
    }
    twiml.hangup();
    return callback(null, twiml);
  }
  const m = /^sip:(\+?\d+)@/.exec(event.To || '');
  const to = m ? m[1] : '';
  const allowed = (context.ALLOWED || '').split(',').map((s) => s.trim()).filter(Boolean);
  const ring = ringOf(event);
  console.log('kid_phone call', event.From, '->', to, lang, ring + 's');
  if (!to || !allowed.includes(to)) {
    // Only reachable when the phone and Twilio disagree about the contacts
    // (or someone else uses the login). Kept short: the phone follows it
    // with its own "ask a grown-up" sentence.
    twiml.say({ language: L.say }, L.cantCall);
    twiml.hangup();
    return callback(null, twiml);
  }
  // No answerOnBridge: the SIP leg is answered at once and Twilio plays
  // ringback in that media stream. Early media then a 200 OK lost all
  // audio after answer behind home NAT (2026-10-10).
  const action = base + '/voice' + (lang === 'en' ? '' : '?lang=' + lang);
  const dial = twiml.dial({ callerId: context.CALLER_ID, timeout: ring, action: action, method: 'POST' });
  dial.number(to);
  return callback(null, twiml);
};
