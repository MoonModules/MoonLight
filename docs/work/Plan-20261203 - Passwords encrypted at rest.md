# Plan: passwords encrypted at rest

**Outcome (2026-12-07): reverted in #286.** Built and verified on hardware, then removed: a review found the sealing buys little over leaving the passwords out of what is served, its key sitting on the same flash, for about 1,100 lines. MoonLight keeps passwords in plain text in the config files and shows them as the mask in the state; this plan stays as the record of the design and why it went.

A stored password lives in its module's `/.config` file as ciphertext under a key that stays on the device, so config files are served, backed up and written back as they are, and the `********` mask stays where a UI needs it: the state API. Kind: Restructure. It replaces the masking of served config files built earlier in this change, whose write path loses a boot-applied WiFi password (review finding 2, below).

## Why

The tree as it stands masks passwords in every config file the file API serves. Three review findings share one root, passwords living as plain text inside files that clients read and write:

- **Finding 2, a written mask loses the password.** A Backup carries `"password":"********"`; restored onto its own device, or opened and saved in the File Manager, `NetworkModule.json` lands on flash with the mask, since that module applies at boot. The next boot reads the mask as "unchanged" with nothing held yet, the password goes empty and the device falls back to its access point. MoonBase reads the mask as the password too. HEAD loses nothing here, so the masking cannot ship as it is.
- **Finding 3, a served file is the live tree.** The masked file is rebuilt from the running modules, so a module that exists only in the file (skipped at boot) is missing from a Backup.
- **Finding 11, sizes tell a length.** A listing's on-disk size against the masked read's length gives a password's length.

Each fix along that line is one more special case around the same root. Encryption at rest removes the root: a file holds a value only its own device can read, so it needs no mask, no rebuild and no size correction.

## End states

| | A: mask in files (the tree now) | B: separate secrets store | C: encrypted in files (this plan) | D: plain files (HEAD) |
|---|---|---|---|---|
| A config file holds | the real password, served masked | no password | ciphertext | the real password, served raw |
| What guards a secret | the mask rule on every read and write path | a path rule: the store is never served | the device key, even when a file leaks | nothing |
| Restore onto the same device | loses a boot-applied password (finding 2) | asks for the WiFi password | keeps every password | keeps every password |
| Restore onto another device | asks | asks | asks (the key differs) | carries the passwords across |
| A leaked Backup | holds no password | holds no password | holds no usable password | holds every password |
| New code | the mask on files, its fixes | the store, routing every secret to it | one cipher, a key per platform, MoonBase's decrypt | none |
| Gains | the passwords leave as the mask | config fully shareable | one file per module, the strongest guarantee | simplest |
| Loses | three findings, more special cases per fix | a second home per secret, a path rule that has to hold | a cipher to maintain, passwords tied to one device | every LAN client reads every password |

**Recommended: C.** A secret stays where its module saves it, no path rule has to hold (finding 1 showed how a path rule leaks under a second spelling), and the guarantee holds even when a file gets out. B is the runner-up: smaller crypto, but two homes per secret and a restore that always asks.

## Design

- **The cipher: ChaCha20-Poly1305 (RFC 8439)**, an authenticated cipher, so a tampered or foreign value fails to open rather than decrypting to garbage. Written here, with no library: ChaCha20 about 50 lines, Poly1305 about 100 (26-bit limbs), the AEAD construction about 40 with a constant-time tag compare, pinned by the RFC's test vectors as `sha256.h` is by FIPS 180-4's: every platform runs the same code (the ESP32 build has mbedTLS's GCM but no ChaCha20, the host and the Teensy have neither). It is one of TLS 1.3's own cipher suites, so a later HTTPS keeps one primitive.
- **The value: `enc1:<key id>:<base64>`.** The key id is the key check value, the first 4 bytes of the key's ChaCha20 keystream for an all-zero nonce, in hex, so a restore can tell whether the target device holds the key without trying it. The base64 carries a random 12-byte nonce, the password padded to 80 bytes (room for WPA2's 64-character hex key) and the 16-byte tag: 144 characters for every password, the associated data naming the slot it belongs to, so the length tells nothing.
- **Randomness: `platform::randomBytes`**, a new platform call the key and every nonce draw from: `esp_fill_random` on ESP32 (the hardware generator), the operating system's entropy call on a computer, the i.MX RT's TRNG on the Teensy. A random 96-bit nonce per seal stays far from a repeat at the number of saves a device makes.
- **The device key: 32 random bytes made on first use, stored outside the filesystem the API serves.** ESP32 in NVS (ESP-IDF's key-value partition at 0x9000, beside the LittleFS partition and out of the file API's reach), where MoonBase reads it too; a computer in a file beside the data folder's served root, so the shipped container keeps it in its `/data` volume next to `/data/MoonLight`, and a container whose volume holds only the served folder makes a new key on each recreate; the Teensy in its EEPROM; Android in the app's private storage. One platform call, `platform::deviceSecretKey`, owns it. A full flash erase takes the key with the files. NVS alone is erased when it runs out of pages or a newer ESP-IDF changes its format, both images then calling `nvs_flash_erase`: the files stay, the key is new, and the old values read as missing and are asked again. An OTA update and a reflash keep NVS.
- **Saving seals, restoring opens.** A Password control and a WiFi row's password are sealed where the module writes its saved file, and opened where a stored file is applied. A value without the `enc1:` prefix is taken as plain text, so a device updated from HEAD reads its plain-text files once and seals them at its next save, and a password typed into a file by hand works the same way. A value that fails to open (another device's key, a tampered file) reads as no password, and the log names the cause.
- **Serving is raw.** A config file is a file like any other on the file API; the state API keeps `********`, and writing the mask there keeps the stored password.
- **Restore.** A value whose key id matches the target device is uploaded as it is; a foreign one makes the restore ask for that WiFi network's password, and list any other password to re-enter in its module, as it does for a missing one.
- **Device groups carry no secret**: a group shares its name, its members, one-byte control slots and applied effect presets, and none of those holds a Password control, so a value sealed on one device never has to open on another.
- **MoonBase** reads the key from NVS and opens the WiFi password it scrapes, through the same header, so the handoff contract's version goes up.

## Impact

- **Users.** Passwords keep working across updates with no action. A Backup restores its passwords onto the device it came from; onto another device it asks for the WiFi password. A config file shows ciphertext where a password was.
- **Flash and RAM.** The cipher is about 2 to 3 KB of code on each image, MoonBase included (measured at step 1); the key 32 bytes; a stored password grows from its length to 158 characters in its file. The work runs only at a save and at a restore, a few milliseconds.
- **Platforms.** Every platform that saves config gets one `deviceSecretKey`: ESP32, the computers, the Teensy, Android.
- **Security.** A LAN client reading the API, or anyone holding a Backup, gets no password. Out of reach of this plan: a password typed into the UI still crosses the LAN as plain HTTP (HTTPS closes it), a client that writes the API can still point MQTT's `broker` or the Hue bridge address at itself (authentication closes it), and someone reading the flash chip gets the key with the files (ESP32 flash encryption closes it, by burning eFuses).
- **HTTPS later.** Its private key goes into the same per-platform key store, and its cipher suite is the same primitive.

## What comes out

From the tree as it stands: `FilesystemModule::writeServedConfig` and the `Secrets::Mask` file path, the served-size correction in `/api/dir` (`listedSize`), the mask detection and the "held" check in `migrate.js`'s `restorePasswords`, and the tests that pin masked files. What stays: the state API's mask, the mask written there meaning "unchanged", the hardened `parseFilePath`, and the access point reading config files like every client.

## Steps

1. ❌ **Randomness.** Built on ESP32, host and Teensy; host-tested, the ESP32 build compiles; the Teensy TRNG awaits a Teensy build and a bench run. `platform::randomBytes` on ESP32, host and Teensy. Test: two draws of 32 bytes differ, and a draw fills every byte it is asked for.
2. ❌ **The seal.** Built, pinned by RFC 8439's vectors (§2.8.2 tag and §2.5.2 tag checked against the RFC); the S3 app grows 4.4 KB with every step here, MoonBase 3 KB (789 KB of 896). `src/core/util/SecretSeal.h`: ChaCha20-Poly1305 and the `enc1:` value, seal and open against a key. Test: RFC 8439's test vectors (the ChaCha20 block, Poly1305 and the AEAD example); a round trip; a wrong key, a changed byte and a cut value each fail to open; every password from 0 to 79 bytes seals to 144 base64 characters, and a value opens only for the slot it was sealed for. Measured: its flash on the S3 app and on MoonBase.
3. ❌ **The device key.** Built; host-tested; the ESP32 key verified on MM-giantWall and MM-testbench-P4 (made on first use, kept through reboots, reflashes and an OTA); the Teensy key awaits a Teensy build and a bench run. `platform::deviceSecretKey` on ESP32 (NVS), host (a file beside the served root), Teensy (EEPROM) and Android (private storage). Test: the host key survives a restart of the app, sits outside every path the file API can name, and a removed key file makes a new key under which an old value fails to open.
4. ❌ **Seal on save, open on restore.** Built, host-tested with finding 2 as a test; on MM-giantWall (S3) and MM-testbench-P4, in the slot-bound 158-character format: the password sealed, a reboot rejoined WiFi, and the file written back as served rejoined after a reboot. Original text: **Seal on save, open on restore.** The Password control writer and reader, and the WiFi rows' saved form. Test: a saved file holds `enc1:` values and no password text; a device boots from that file and joins with the password; a plain-text file is read and sealed at the next save; a foreign value reads as no password and the log says why; finding 2 as a test: the file written back through the file API, then a boot from it, keeps the WiFi password.
5. ❌ **Serve raw.** Built; a served config file is byte for byte the stored one (host test). Original text: **Serve raw.** The masked-file path and `listedSize` come out; a config file streams as stored. Test: a served config file is byte for byte the stored one; a module skipped at boot is in a Backup.
6. ❌ **Restore.** Built; `backup-bundle.test.mjs` pins the same device, another device, a password left out and a plain-text Backup. Original text: **Restore.** `restorePasswords` compares key ids with the target's, which `/api/system` reports. Test (`backup-bundle.test.mjs`): a Backup restored onto its own device uploads its values as they are and asks nothing; onto another device it asks for the WiFi password and lists the rest.
7. ❌ **MoonBase.** Built; handoff version 3; on MM-giantWall and on MM-testbench-P4 (its WiFi through the C6, now in MoonBase) MoonBase opened the sealed password, joined WiFi and installed the app over the air; `unit_MoonBaseContract` opens the sealed password with the app's key; on MM-giantWall MoonBase opened it from NVS, joined in 11 s and installed the app over the air. Original text: **MoonBase.** It reads the key from NVS and opens the scraped WiFi password; the handoff version goes up. Test: `unit_MoonBaseContract` scrapes and opens a sealed `NetworkModule.json` with the key the app made.
8. ❌ **Docs.** `security.md`, `backup-and-restore.md`, MIGRATING, `openapi.yaml` (`secretsKeyCheck`). Original text: **Docs.** `security.md`'s Secrets section, `backup-and-restore.md`, a MIGRATING entry (passwords in files become ciphertext, a Backup restores its passwords onto its own device), `openapi.yaml`.
9. ❌ **On hardware.** ESP32 verified on MM-giantWall (S3) and MM-testbench-P4 (its key drawn with the bootloader entropy source, since the P4 has no radio of its own); the Teensy's TRNG and EEPROM key await a Teensy build and a bench run. Original text: **On hardware.** On a bench board: the saved file shows `enc1:` values; a reboot joins WiFi; a Backup restored onto the same board keeps WiFi through a reboot; MoonBase joins and installs over the air (MM-giantWall, which needs its TX power cap). Stop rule: any of these failing is fixed before step 9 is ✅.

## Backlog


- Clearing a stored secret when its host changes (MQTT `broker`, the Hue bridge address), so a client cannot redirect a password: an authentication topic.
- HTTPS, reusing the key store and the primitive.
