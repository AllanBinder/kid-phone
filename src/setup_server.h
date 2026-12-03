/*
 * Setup web page served by the phone on the home network:
 * http://kidphone.local/ (mDNS) or http://<ip>/.
 *
 *   GET  /                 the setup page (one self-contained HTML file in flash)
 *   GET  /api/status       WiFi, Twilio, contacts with availability, clock,
 *                          handset, incoming calls (with the registration),
 *                          call (with any incoming caller) and setup
 *                          progress (JSON)
 *   POST /api/provision    {account_sid, auth_token, contacts}: Twilio setup;
 *                          only the numbers if the phone is already set up
 *   POST /api/contacts     {contacts}: names, button order and schedules, no
 *                          token; 409 needs_token if the set of numbers changed
 *   POST /api/call         {contact}: test call (same rules as that button)
 *   POST /api/settings     {max_call_minutes}: longest call, no token
 *   POST /api/secret       {smtp_host, smtp_port, smtp_security, smtp_user,
 *                          smtp_pass, from_name, kid_name, max_seconds,
 *                          hourly_cap, bedtime_ok}: secret message email and
 *                          limits; an empty smtp_pass keeps the saved one
 *   POST /api/secret/test  {}: send a test email to the login's own address
 *   POST /api/ringer/test  {}: ring the ringer speaker for about 3 s (409
 *                          during a call or with no ringer pin)
 *   POST /api/hangup       hang up, or decline a call ringing here
 *   POST /api/factory_reset {confirm: "RESET"}: erase all settings, reboot
 *                          into setup (400 unless confirm is exactly RESET)
 *   GET  /api/wifi         current network (ssid, rssi, ip, state) and the
 *                          saved networks (SSIDs only)
 *   POST /api/wifi/scan    {}: nearby networks, one per SSID, strongest first
 *                          (409 during a call)
 *   POST /api/wifi/add     {ssid, password}: save a network (same SSID = new
 *                          password); the current connection is kept
 *   POST /api/wifi/remove  {ssid, confirm}: forget one; the network the phone
 *                          is on needs confirm: true, the last one is refused
 *
 * No secret is ever returned (the Twilio token, SIP password, key secret or
 * the email app password). POST bodies must be application/json, which a
 * cross-site page cannot send without a CORS preflight this server never
 * answers; the Host header must be kidphone.local or an IP (DNS rebinding).
 */
#pragma once

/* Start mDNS and the HTTP server. Call after wifi_start(). */
void setup_server_start(void);
