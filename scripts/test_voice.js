// Mock test for the Twilio Function. Run: node scripts/test_voice.js
const assert = require('assert');
const path = require('path').resolve(process.argv[2] || require('path').join(__dirname, '..', 'twilio', 'voice.js'));
class Node {
  constructor(name, attrs) { this.name = name; this.attrs = attrs || {}; this.kids = []; this.text = ''; }
  add(name, a, b) {
    const n = new Node(name, typeof a === 'object' ? a : {});
    n.text = typeof a === 'string' ? a : (b || '');
    this.kids.push(n);
    return n;
  }
}
class VoiceResponse extends Node {
  constructor() { super('Response'); }
  say(a, b) { return this.add('Say', a, b); }
  play(a) { return this.add('Play', a); }
  pause(a) { return this.add('Pause', a); }
  hangup() { return this.add('Hangup'); }
  reject() { return this.add('Reject'); }
  record(a) { return this.add('Record', a); }
  redirect(a, url) { return this.add('Redirect', a, url); }
  gather(a) {
    const g = this.add('Gather', a);
    g.say = (x, y) => g.add('Say', x, y);
    return g;
  }
  dial(a) {
    const d = this.add('Dial', a);
    d.sip = (u) => d.add('Sip', u);
    d.number = (u) => d.add('Number', u);
    return d;
  }
}
global.Twilio = { twiml: { VoiceResponse } };
const fn = require(path);
const ctx = {
  DOMAIN_NAME: 'kp-1234-prod.twil.io', CALLER_ID: '+15550000000', ALLOWED: '+15551112222',
  INCOMING: '+15553334444', INCOMING_EXTRA: 'none', SIP_USER: 'kidphone-abcdef',
  SIP_DOMAIN: 'kid-phone.sip.twilio.com', PHONE_KEY: 'AbCdEfGh23456789AbCdEfGh23456789',
};
const logs = [];
const origLog = console.log;
console.log = (...a) => logs.push(a.join(' '));
function run(c, e) { let out; fn.handler(c, e, (err, t) => { assert.ifError(err); out = t; }); return out; }

// allowed caller
let t = run(ctx, { From: '+15553334444', To: '+15550000000' });
const dial = t.kids.find((k) => k.name === 'Dial');
assert(dial, 'dial');
const sip = dial.kids[0];
assert.strictEqual(sip.name, 'Sip');
assert.strictEqual(sip.text, 'sip:kidphone-abcdef@kid-phone.sip.twilio.com?X-Kidphone-From=%2B15553334444&X-Kidphone-Key=' + ctx.PHONE_KEY);
assert.strictEqual(dial.attrs.action, 'https://kp-1234-prod.twil.io/voice?leg=in');
assert(!logs.some((l) => l.includes(ctx.PHONE_KEY)), 'key logged');

// stranger
t = run(ctx, { From: '+15559998888', To: '+15550000000' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Reject']);
// withheld
t = run(ctx, { From: '+266696687', To: '+15550000000' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Reject']);
// no key variable: refused
t = run(Object.assign({}, ctx, { PHONE_KEY: '' }), { From: '+15553334444', To: '+15550000000' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Reject']);

// incoming dial action branches
const say = (r) => r.kids.filter((k) => k.name === 'Say').map((k) => k.text);
t = run(ctx, { From: '+15553334444', To: '+15550000000', leg: 'in', DialCallStatus: 'busy', DialSipResponseCode: '486' });
assert.deepStrictEqual(say(t), ["The kid phone can't take a call right now. Please try again later."]);
t = run(ctx, { From: '+15553334444', To: '+15550000000', leg: 'in', DialCallStatus: 'no-answer', DialSipResponseCode: '480' });
assert.deepStrictEqual(say(t), ['Nobody answered the kid phone. Please try again later.']);
t = run(ctx, { From: '+15553334444', To: '+15550000000', leg: 'in', DialCallStatus: 'busy', DialSipResponseCode: '603' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Hangup']);
t = run(ctx, { From: '+15553334444', To: '+15550000000', leg: 'in', DialCallStatus: 'failed', DialSipResponseCode: '603' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Hangup']);
t = run(ctx, { From: '+15553334444', To: '+15550000000', leg: 'in', DialCallStatus: 'completed' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Hangup']);

// outbound unchanged
t = run(ctx, { From: 'sip:kidphone-abcdef@kid-phone.sip.twilio.com', To: 'sip:+15551112222@kid-phone.sip.twilio.com', SipDomainSid: 'SD1', 'SipHeader_X-Kidphone-Lang': 'fr', 'SipHeader_X-Kidphone-Ring': '20' });
const od = t.kids.find((k) => k.name === 'Dial');
assert.strictEqual(od.attrs.callerId, '+15550000000');
assert.strictEqual(od.attrs.timeout, 20);
assert.strictEqual(od.attrs.action, 'https://kp-1234-prod.twil.io/voice?lang=fr');
assert.strictEqual(od.kids[0].name, 'Number');
assert.strictEqual(od.kids[0].text, '+15551112222');
t = run(ctx, { From: 'sip:kidphone-abcdef@kid-phone.sip.twilio.com', To: 'sip:+15559990000@kid-phone.sip.twilio.com', SipDomainSid: 'SD1' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Say', 'Hangup']);
t = run(ctx, { From: 'sip:kidphone-abcdef@kid-phone.sip.twilio.com', To: 'sip:+15551112222@kid-phone.sip.twilio.com', SipDomainSid: 'SD1', DialCallStatus: 'no-answer', lang: 'fr' });
assert.deepStrictEqual(t.kids.map((k) => k.name), ['Play', 'Pause', 'Hangup']);
assert.strictEqual(t.kids[0].text, 'https://kp-1234-prod.twil.io/no-answer-fr.wav');

// ---------- caller code ----------
const names = (r) => r.kids.map((k) => k.name);
const cctx = Object.assign({}, ctx, { CALLER_CODE: '4821' });
const sipUri = 'sip:kidphone-abcdef@kid-phone.sip.twilio.com?X-Kidphone-From=%2B15553334444&X-Kidphone-Key=' + ctx.PHONE_KEY;
const noDial = (r) => assert(!JSON.stringify(r).includes('"Dial"') && !JSON.stringify(r).includes(ctx.PHONE_KEY), 'no dial');
function checkGather(r, tries) {
  assert.deepStrictEqual(names(r).slice(-2), ['Gather', 'Redirect']);
  const g = r.kids[r.kids.length - 2];
  const action = 'https://kp-1234-prod.twil.io/voice?leg=code&try=' + tries;
  assert.strictEqual(g.attrs.input, 'dtmf');
  assert.strictEqual(g.attrs.numDigits, 4);
  assert(g.attrs.timeout >= 5 && g.attrs.timeout <= 15, 'timeout');
  assert.strictEqual(g.attrs.action, action);
  assert.strictEqual(g.attrs.method, 'POST');
  assert.deepStrictEqual(g.kids.map((k) => k.name), ['Say']);
  assert.strictEqual(r.kids[r.kids.length - 1].text, action);
  noDial(r);
}
// code set + listed caller: Gather, no Dial
t = run(cctx, { From: '+15553334444', To: '+15550000000' });
assert.deepStrictEqual(names(t), ['Gather', 'Redirect']);
checkGather(t, 0);
// crafted Digits on the first request do not skip the Gather
t = run(cctx, { From: '+15553334444', To: '+15550000000', Digits: '4821' });
checkGather(t, 0);
// correct digits: dial with both headers
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '0', Digits: '4821' });
let cd = t.kids.find((k) => k.name === 'Dial');
assert(cd, 'dial after code');
assert.strictEqual(cd.kids[0].text, sipUri);
assert.strictEqual(cd.attrs.action, 'https://kp-1234-prod.twil.io/voice?leg=in');
assert.strictEqual(cd.attrs.callerId, '+15553334444');
// correct on the last try still dials
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '2', Digits: '4821' });
assert(t.kids.find((k) => k.name === 'Dial'), 'dial on last try');
// wrong digits: say not right, ask again with try+1
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '0', Digits: '1234' });
assert.strictEqual(t.kids[0].name, 'Say');
assert.strictEqual(t.kids[0].text, 'That code was not right.');
checkGather(t, 1);
// no input (the Redirect, no Digits): counts as wrong
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '1' });
assert.strictEqual(t.kids[0].text, 'That code was not right.');
checkGather(t, 2);
// prefix / longer input is wrong
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '0', Digits: '48210' });
checkGather(t, 1);
// third failure hangs up
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '2', Digits: '0000' });
assert.deepStrictEqual(names(t), ['Say', 'Say', 'Hangup']);
assert.strictEqual(t.kids[1].text, 'Goodbye.');
noDial(t);
// forged / missing try ends the call
for (const tr of [undefined, '', '-1', '9', 'abc', '01']) {
  t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: tr, Digits: '0000' });
  assert.deepStrictEqual(names(t), ['Say', 'Say', 'Hangup'], 'try ' + tr);
}
// leg=code from a stranger, even with the right digits: hang up, no dial
t = run(cctx, { From: '+15559998888', To: '+15550000000', leg: 'code', try: '0', Digits: '4821' });
assert.deepStrictEqual(names(t), ['Hangup']);
// unknown leg: hang up
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'xyz', Digits: '4821' });
assert.deepStrictEqual(names(t), ['Hangup']);
// leg=in with digits never dials
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'in', Digits: '4821' });
assert.deepStrictEqual(names(t), ['Hangup']);
// a Dial action (DialCallStatus) on leg=code never dials
t = run(cctx, { From: '+15553334444', To: '+15550000000', leg: 'code', try: '0', Digits: '4821', DialCallStatus: 'completed' });
assert.deepStrictEqual(names(t), ['Hangup']);
// stranger with a code set: Reject, no Gather
t = run(cctx, { From: '+15559998888', To: '+15550000000' });
assert.deepStrictEqual(names(t), ['Reject']);
t = run(cctx, { From: '+266696687', To: '+15550000000' });
assert.deepStrictEqual(names(t), ['Reject']);
// no code set ("none", missing): dial at once
for (const v of ['none', undefined, '']) {
  t = run(Object.assign({}, ctx, { CALLER_CODE: v }), { From: '+15553334444', To: '+15550000000' });
  assert.deepStrictEqual(names(t), ['Dial'], 'code ' + v);
  assert.strictEqual(t.kids[0].kids[0].text, sipUri);
}
// malformed code: refused rather than let through
t = run(Object.assign({}, ctx, { CALLER_CODE: '12ab' }), { From: '+15553334444', To: '+15550000000' });
assert.deepStrictEqual(names(t), ['Reject']);
// extra list caller with an 8 digit code
const x8 = Object.assign({}, ctx, { CALLER_CODE: '12345678', INCOMING_EXTRA: '+15557770000' });
t = run(x8, { From: '+15557770000', To: '+15550000000' });
assert.strictEqual(t.kids[0].attrs.numDigits, 8);
t = run(x8, { From: '+15557770000', To: '+15550000000', leg: 'code', try: '0', Digits: '12345678' });
assert(t.kids.find((k) => k.name === 'Dial'), 'extra dial');
// outbound unchanged with a code set (and a crafted leg is ignored there)
t = run(cctx, { From: 'sip:kidphone-abcdef@kid-phone.sip.twilio.com', To: 'sip:+15551112222@kid-phone.sip.twilio.com', SipDomainSid: 'SD1', leg: 'code', Digits: '4821' });
assert.deepStrictEqual(names(t), ['Dial']);
assert.strictEqual(t.kids[0].kids[0].name, 'Number');
assert.strictEqual(t.kids[0].kids[0].text, '+15551112222');
assert.strictEqual(t.kids[0].attrs.action, 'https://kp-1234-prod.twil.io/voice');
// never logged: the code or the digits typed
assert(!logs.some((l) => l.includes('4821') || l.includes('12345678') || l.includes('48210') || l.includes(ctx.PHONE_KEY)), 'code logged');
console.log = origLog;
console.log('all voice.js checks passed');
