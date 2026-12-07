/// The per-type JSON writing and parsing every consumer shares, so adding a ControlType is one edit here. Kept out of Control.h, which the module headers include only to call addX(), and ControlList's setters and grow, one copy for every defineControls.

#include "core/module/Control.h"

#include "core/util/JsonSink.h"
#include "core/util/JsonUtil.h"
#include "core/util/SecretSeal.h"       // the device's own file keeps a password sealed
#include "platform/platform_system.h"   // deviceSecretKey, randomBytes

#include <climits>
#include <cstdint>
#include <cstring>

#include <type_traits>

namespace mm {

void sanitizeHostname(char* buf) MM_NONBLOCKING {
    if (!buf) return;
    char* w = buf;                       // the write cursor, which compacts in place
    bool pendingDash = false;            // emit one hyphen before the next keeper
    for (const char* r = buf; *r; ++r) {
        const char c = *r;
        const bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                       || (c >= '0' && c <= '9') || c == '-';
        if (keep) {
            // The name starts with a letter or digit, so a leading hyphen, from a run or a literal one, drops.
            if (c == '-' && w == buf) continue;
            if (pendingDash && w != buf) *w++ = '-';
            pendingDash = false;
            *w++ = c;
        } else {
            pendingDash = true;          // deferring drops a trailing run entirely
        }
    }
    // Literal hyphens are kept as written, so loop to strip every trailing one.
    while (w != buf && w[-1] == '-') --w;
    *w = '\0';
}

void ControlList::addControl(const char* name, uint8_t& var, uint8_t min, uint8_t max) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Uint8, min, max};
}

void ControlList::addControl(const char* name, uint16_t& var, uint16_t min, uint16_t max) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Uint16, min, max};
}

void ControlList::addControl(const char* name, int16_t& var, int16_t min, int16_t max) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Int16, min, max};
}

void ControlList::addControl(const char* name, int32_t& var, int32_t min, int32_t max) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Int32, min, max};
}

void ControlList::addPin(const char* name, int8_t& var, int16_t min, int16_t max) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Pin, min, max};
}

void ControlList::addControl(const char* name, bool& var) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, 0, ControlType::Bool, 0, 1};
}

void ControlList::addText(const char* name, char* var, uint16_t bufSize, bool (*validate)(const char*)) {
    if (!grow(name)) return;
    controls_[count_++] = {.ptr = var, .name = name, .type = ControlType::Text,
                           .max = bufSize, .validate = validate};
}

void ControlList::addTextArea(const char* name, char* var, uint16_t bufSize, bool (*validate)(const char*)) {
    if (!grow(name)) return;
    controls_[count_++] = {.ptr = var, .name = name, .type = ControlType::TextArea,
                           .max = bufSize, .validate = validate};
}

void ControlList::addFilePath(const char* name, char* var, uint16_t bufSize, const FilePathPick& pick, bool (*validate)(const char*)) {
    if (!grow(name)) return;
    controls_[count_++] = {.ptr = var, .name = name,
                           .aux = reinterpret_cast<uintptr_t>(&pick[0]),
                           .type = ControlType::FilePath,
                           .max = bufSize, .validate = validate};
}

void ControlList::addFilePath(const char* name, char* var, uint16_t bufSize, bool (*validate)(const char*)) {
    if (!grow(name)) return;
    controls_[count_++] = {.ptr = var, .name = name, .aux = 0,
                           .type = ControlType::FilePath,
                           .max = bufSize, .validate = validate};
}

void ControlList::addPassword(const char* name, char* var, uint8_t bufSize, bool (*validate)(const char*)) {
    if (!grow(name)) return;
    controls_[count_++] = {.ptr = var, .name = name, .type = ControlType::Password,
                           .max = bufSize, .validate = validate};
}

void ControlList::addReadOnly(const char* name, char* var, uint8_t bufSize) {
    if (!grow(name)) return;
    controls_[count_++] = {var, name, 0, ControlType::ReadOnly, 0, bufSize};
}

void ControlList::addReadOnlyInt(const char* name, int8_t& var, const char* unit) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, reinterpret_cast<uintptr_t>(unit),
                           ControlType::ReadOnlyInt, 0, 0};
}

void ControlList::addPalette(const char* name, uint8_t& var, PaletteOptionsFn optionsFn, uint8_t optionCount) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, reinterpret_cast<uintptr_t>(optionsFn), ControlType::Palette, 0, optionCount};
}

void ControlList::addSelect(const char* name, uint8_t& var, const char* const* options, uint8_t optionCount) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, reinterpret_cast<uintptr_t>(options), ControlType::Select, 0, optionCount};
}

void ControlList::addProgress(const char* name, uint32_t& var, uint32_t total, ProgressUnit unit) {
    if (!grow(name)) return;
    controls_[count_++] = {&var, name, total, ControlType::Progress, static_cast<int32_t>(unit), 0};
}

void ControlList::addIPv4(const char* name, uint8_t* var) {
    if (!grow(name)) return;
    controls_[count_++] = {var, name, 0, ControlType::IPv4, 0, 0};
}

void ControlList::addList(const char* name, ListSource& source) {
    if (!grow(name)) return;
    // A non-const reference, since restoring a list repopulates the source's rows.
    controls_[count_++] = {&source, name, 0, ControlType::List, 0, 0};
}

void ControlList::addButton(const char* name, bool confirm) {
    if (!grow(name)) return;
    controls_[count_++] = {nullptr, name, confirm ? 1u : 0u, ControlType::Button, 0, 0};
}

void ControlList::shrinkToFit() {
    if (count_ == capacity_) return;
    auto* fitted = count_ ? new (std::nothrow) ControlDescriptor[count_] : nullptr;
    if (count_ && !fitted) return;
    for (uint8_t i = 0; i < count_; i++) fitted[i] = controls_[i];
    delete[] controls_;
    controls_ = fitted;
    capacity_ = count_;
}

void ControlList::setHidden(uint8_t i, bool hidden) {
    if (i < count_) controls_[i].hidden = hidden;
}

void ControlList::setDefault(uint8_t i, int32_t def) {
    if (i < count_) controls_[i].def = def;
}

void ControlList::setReadOnly(uint8_t i, bool readonly) {
    if (i < count_) controls_[i].readonly = readonly;
}

void ControlList::setAdvanced(uint8_t i, bool advanced) {
    if (i < count_) controls_[i].minMode = advanced ? kModeExpert : kModeUser;
}

void ControlList::setDeveloper(uint8_t i) {
    if (i < count_) controls_[i].minMode = kModeDeveloper;
}

void ControlList::setNumberField(uint8_t i, bool numberField) {
    if (i < count_) controls_[i].numberField = numberField;
}

void ControlList::setCatalogField(uint8_t i) {
    if (i < count_) controls_[i].catalog = true;
}

void ControlList::setReceiversField(uint8_t i) {
    if (i < count_) controls_[i].receivers = true;
}

void ControlList::setHexField(uint8_t i) {
    if (i < count_) controls_[i].numberField = controls_[i].hex = true;
}

void ControlList::setUnit(uint8_t i, const char* unit) {
    if (i >= count_) return;
    const ControlType t = controls_[i].type;
    // A numeric leaves aux unused, so its unit fits the descriptor as it is.
    if (t == ControlType::Uint8 || t == ControlType::Uint16 || t == ControlType::Int16 || t == ControlType::Int32)
        controls_[i].aux = reinterpret_cast<uintptr_t>(unit);
}

void ControlList::setPersistLabel(uint8_t i, bool persistLabel) {
    if (i < count_) controls_[i].persistLabel = persistLabel;
}

void ControlList::setFader(uint8_t i, bool fader, const char* target) {
    if (i < count_) { controls_[i].fader = fader; controls_[i].surfaceTarget = target; }
}

void ControlList::setEncoder(uint8_t i, bool encoder, const char* target) {
    if (i < count_) { controls_[i].encoder = encoder; controls_[i].surfaceTarget = target; }
}

void ControlList::setSwitchRow(uint8_t i, bool switchRow, const char* target) {
    if (i < count_) { controls_[i].switchRow = switchRow; controls_[i].surfaceTarget = target; }
}

void ControlList::setDisplayStrip(uint8_t i, bool strip) {
    if (i < count_) controls_[i].displayStrip = strip;
}

void ControlList::setLive(uint8_t i, bool live) {
    if (i < count_) controls_[i].live = live;
}

bool ControlList::grow(const char* name) {
    if (count_ < capacity_) return true;
    const uint8_t newCap = capacity_ == 0 ? 4 : capacity_ >= 128 ? 255 : static_cast<uint8_t>(capacity_ * 2);
    auto* newArr = count_ < 255 ? new (std::nothrow) ControlDescriptor[newCap] : nullptr;
    if (!newArr) {
        std::printf("controls: no room for %s\n", name ? name : "");
        return false;
    }
    for (uint8_t i = 0; i < count_; i++) newArr[i] = controls_[i];
    delete[] controls_;
    controls_ = newArr;
    capacity_ = newCap;
    return true;
}

/// The longest option or palette name a value is saved and matched by; a parsed value longer than this was truncated, so it names nothing.
constexpr size_t kMaxLabel = 63;

const char* controlTypeName(ControlType t) {
    switch (t) {
        case ControlType::Uint8:       return "uint8";
        case ControlType::Uint16:      return "uint16";
        case ControlType::Int16:       return "int16";
        case ControlType::Int32:       return "int32";
        case ControlType::Pin:         return "pin";
        case ControlType::Bool:        return "bool";
        case ControlType::Text:        return "text";
        case ControlType::TextArea:    return "textarea";
        case ControlType::FilePath:    return "filepath";
        case ControlType::Password:    return "password";
        case ControlType::ReadOnly:    return "display";
        case ControlType::ReadOnlyInt: return "display-int";
        case ControlType::Select:      return "select";
        case ControlType::Palette:     return "palette";
        case ControlType::Progress:    return "progress";
        case ControlType::IPv4:        return "ipv4";
        case ControlType::List:        return "list";
        case ControlType::Button:      return "button";
    }
    return "unknown";
}

bool isPersistable(const ControlDescriptor& c) {
    // LIVE STATE is never written: a value something drives continuously (a script sweeping a fader, a sensor reading) is not configuration, whatever its type. See ControlDescriptor::live.
    if (c.live) return false;
    // A List defers to its source: rows re-derived at setup are not worth writing (see ListSource::persistsList). Every other type answers from the type alone.
    if (c.type == ControlType::List) {
        auto* src = static_cast<ListSource*>(c.ptr);
        if (src && !src->persistsList()) return false;
    }
    return isPersistable(c.type);
}

bool isPersistable(ControlType t) {
    // Display-only / device-derived types: no point saving, the next tick1s overwrites them.
    switch (t) {
        case ControlType::ReadOnly:
        case ControlType::ReadOnlyInt:
        case ControlType::Progress:
        case ControlType::Button:      // momentary action, no value to save
            return false;
        case ControlType::List:
            // Persistable now: the List value is a JSON array the recursive mm::json reader round-trips, restored via ListSource::restoreList (see applyControlValue). The source owns its (de)serialization.
            return true;
        default:
            return true;
    }
}

bool hasDefault(ControlType t) {
    // Defaults are emitted in /api/types so the UI can render a reset-to-default ↺ button. Password is excluded (a default would defeat the secret); the non-persistable types are also excluded (no user input shape to seed).
    if (!isPersistable(t)) return false;
    return t != ControlType::Password;
}

// One home of the seal step: the device key, a fresh nonce, then the seal.
static bool sealWithDeviceKey(const char* slot, const char* secret, char* out, size_t cap) {
    uint8_t key[32], nonce[12];
    const bool ok = platform::deviceSecretKey(key) && platform::randomBytes(nonce, sizeof(nonce))
                    && seal::seal(key, nonce, slot, secret, out, cap);
    seal::detail::wipe(key, sizeof(key));
    return ok;
}

SealOutcome sealSecretNode(json::JsonDoc& doc, const json::JsonNode* node, const char* slot) {
    const char* value = node->str;
    if (!value || !value[0] || std::strcmp(value, kPasswordMask) == 0 || seal::isSealed(value)) return SealOutcome::Unchanged;
    char sealed[seal::kSealedChars + 1];
    const bool ok = sealWithDeviceKey(slot, value, sealed, sizeof(sealed)) && json::setString(doc, node, sealed);
    return ok ? SealOutcome::Sealed : SealOutcome::Failed;
}

void writeSealedSecret(JsonSink& sink, const char* slot, const char* secret) {
    if (!secret[0]) { sink.append("\"\""); return; }
    char sealed[seal::kSealedChars + 1];
    const bool ok = sealWithDeviceKey(slot, secret, sealed, sizeof(sealed));
    if (ok) { sink.writeJsonString(sealed); return; }
    // Fail closed: the document is marked incomplete, so the save keeps the file it has and retries, and the password stays off the disk in plain text.
    std::printf("the password for %s could not be sealed (no device key, no random source, or over %u bytes): the save waits\n", slot, static_cast<unsigned>(seal::kMaxSecretBytes));
    sink.writeJsonString("");
    sink.markIncomplete();
}

bool openStoredSecret(const char* slot, const char* value, char* out, size_t cap) {
    if (!seal::isSealed(value)) {
        // Plain text whole or not at all: a cut one would be saved later as the password.
        if (std::strlen(value) >= cap) { if (cap) out[0] = '\0'; return false; }
        std::snprintf(out, cap, "%s", value);
        return true;
    }
    uint8_t key[32];
    const bool keyed = platform::deviceSecretKey(key);
    const bool ok = keyed && seal::open(key, slot, value, out, cap);
    const bool mine = keyed && seal::sealedFor(key, value);   // decided while the key is still in hand
    seal::detail::wipe(key, sizeof(key));
    if (ok) return true;
    if (cap) out[0] = '\0';
    const char* why = !keyed ? "the device key cannot be read" : mine ? "it was changed or belongs to another place" : "it was sealed by another device";
    std::printf("the stored password for %s reads as none: %s\n", slot, why);
    return false;
}

// Exactly eight asterisks, probed in a buffer one wider than the mask so a longer value differs from it.
bool isPasswordMask(const char* json, const char* key) {
    char probe[sizeof(kPasswordMask) + 1] = {};   // zeroed: an absent or non-string value leaves it empty
    mm::json::parseString(json, key, probe, sizeof(probe));
    return std::strcmp(probe, kPasswordMask) == 0;
}

// A Password written as the mask keeps the stored one; a sealed value opens for this control or is refused, plain text stands, and a validator sees the plain value before the write.
static ApplyResult applyPassword(const ControlDescriptor& c, const char* json, const char* key) {
    if (isPasswordMask(json, key)) return ApplyResult::Ok;   // "unchanged"
    char value[seal::kSealedChars + 1] = {};
    mm::json::parseString(json, key, value, sizeof(value));
    char plain[seal::kMaxSecretBytes + 1] = {};
    // A sealed value that fails to open is refused like any malformed value: the stored password stays.
    const bool valid = openStoredSecret(c.name, value, plain, sizeof(plain)) && (!c.validate || c.validate(plain));
    if (valid) std::snprintf(static_cast<char*>(c.ptr), static_cast<size_t>(c.max > 0 ? c.max : 16), "%s", plain);
    seal::detail::wipe(plain, sizeof(plain));
    return valid ? ApplyResult::Ok : ApplyResult::Malformed;
}

void writePasswordMask(JsonSink& sink, const char* password) {
    if (password[0]) sink.writeJsonString(kPasswordMask);
    else sink.append("\"\"");
}

// Sealed in the device's own file, plain for a comparison in memory, the mask anywhere else.
static void writePasswordValue(JsonSink& sink, const char* slot, const char* password, bool saving, bool sealed) {
    if (!saving) writePasswordMask(sink, password);
    else if (sealed) writeSealedSecret(sink, slot, password);
    else sink.writeJsonString(password);
}

void writeControlValue(JsonSink& sink, const ControlDescriptor& c, bool saving, bool sealed) {
    switch (c.type) {
        case ControlType::Uint8:
            sink.appendf("%u", *static_cast<uint8_t*>(c.ptr));
            return;
        case ControlType::Uint16:
            sink.appendf("%u", *static_cast<uint16_t*>(c.ptr));
            return;
        case ControlType::Int16:
            sink.appendf("%d", *static_cast<int16_t*>(c.ptr));
            return;
        case ControlType::Int32:
            // int is 32-bit on every target; int32_t is `long` on Xtensa, so %d alone mismatches.
            sink.appendf("%d", static_cast<int>(*static_cast<int32_t*>(c.ptr)));
            return;
        case ControlType::Pin:   // int8_t storage; serialized as a plain integer
            sink.appendf("%d", *static_cast<int8_t*>(c.ptr));
            return;
        case ControlType::Bool:
            sink.append(*static_cast<bool*>(c.ptr) ? "true" : "false");
            return;
        case ControlType::Password:
            writePasswordValue(sink, c.name, static_cast<char*>(c.ptr), saving, sealed);
            return;
        case ControlType::Text:
        case ControlType::TextArea:
        case ControlType::FilePath:
        case ControlType::ReadOnly:
            // Char buffers, written straight into the sink with no truncation.
            sink.writeJsonString(static_cast<char*>(c.ptr));
            return;
        case ControlType::ReadOnlyInt:
            sink.appendf("%d", *static_cast<int8_t*>(c.ptr));
            return;
        case ControlType::Select:
            // persistLabel: the option STRING, for enumerated option lists whose index is not stable across boots; the apply path matches it back by label. Otherwise the index.
            if (c.persistLabel && c.aux) {
                const uint8_t sel = *static_cast<uint8_t*>(c.ptr);
                auto* options = reinterpret_cast<const char* const*>(c.aux);
                if (sel < c.max) { sink.writeJsonString(options[sel]); return; }
            }
            sink.appendf("%u", *static_cast<uint8_t*>(c.ptr));
            return;
        case ControlType::Palette:
            // persistLabel: the NAME, since a scripted palette's index moves as files come and go; the swatches ride in writeControlMetadata.
            if (c.persistLabel && c.aux) {
                char name[kMaxLabel + 1] = {};
                JsonSink names(name, sizeof(name));
                names.requestName(*static_cast<uint8_t*>(c.ptr));
                reinterpret_cast<PaletteOptionsFn>(c.aux)(names);
                if (name[0] && !names.overflowed()) { sink.writeJsonString(name); return; }
            }
            sink.appendf("%u", *static_cast<uint8_t*>(c.ptr));
            return;
        case ControlType::Progress:
            sink.appendf("%lu",
                         static_cast<unsigned long>(*static_cast<uint32_t*>(c.ptr)));
            return;
        case ControlType::IPv4: {
            char ipStr[16];
            formatDottedQuad(ipStr, static_cast<const uint8_t*>(c.ptr));
            sink.appendf("\"%s\"", ipStr);
            return;
        }
        case ControlType::List: {
            // The row summaries, straight from the module's own data; the details ride writeControlMetadata, so the value stays what the collapsed list shows.
            const auto* src = static_cast<const ListSource*>(c.ptr);
            sink.append("[");
            if (src) {
                const ListRow n = saving ? src->listSavedRowCount() : src->listRowCount();
                for (ListRow r = 0; r < n; r++) {
                    if (r > 0) sink.append(",");
                    // Saving writes what the file keeps, which may be more than the collapsed row shows.
                    if (saving) src->writeListRowSaved(sink, r, sealed);
                    else src->writeListRow(sink, r);
                }
            }
            sink.append("]");
            return;
        }
        case ControlType::Button:
            // Momentary action, no stored value. Emit a placeholder so the control object is well-formed JSON; the UI renders a button and ignores it.
            sink.append("0");
            return;
    }
}

// A declared default, emitted only when one was set, so the wire format and every module relying on the type-level defaults in /api/types stay as they are.
static void writeDefault(JsonSink& sink, const ControlDescriptor& c) {
    if (c.def != ControlDescriptor::kNoDefault) sink.appendf(",\"default\":%d", static_cast<int>(c.def));
}

void writeListDetail(JsonSink& sink, const ControlDescriptor& c) {
    const auto* src = static_cast<const ListSource*>(c.ptr);
    sink.append(",\"detail\":[");
    if (src) {
        const ListRow n = src->listRowCount();
        for (ListRow r = 0; r < n; r++) {
            if (r > 0) sink.append(",");
            src->writeListRowDetail(sink, r);
        }
    }
    sink.append("]");
}

void writeControlMetadata(JsonSink& sink, const ControlDescriptor& c) {
    // Before the switch: every branch below returns, and a declared default belongs to the control whatever its type is.
    writeDefault(sink, c);
    switch (c.type) {
        case ControlType::Uint8:
        case ControlType::Uint16:
        case ControlType::Int16:
        case ControlType::Int32:
        case ControlType::Pin:
            // A real [min,max]: a slider's range, and for a Pin, which renders as a plain number, the valid GPIO span.
            sink.appendf(",\"min\":%d,\"max\":%d", static_cast<int>(c.min),
                         static_cast<int>(c.max));
            // The unit setUnit gave it, drawn after the field; setUnit gives a Pin none.
            if (c.aux) {
                sink.append(",\"unit\":");
                sink.writeJsonString(reinterpret_cast<const char*>(c.aux));
            }
            return;
        case ControlType::ReadOnlyInt: {
            // aux holds a borrowed const char* unit suffix (set via addReadOnlyInt). The UI renders "<value> <unit>" verbatim.
            const char* unit = reinterpret_cast<const char*>(c.aux);
            sink.appendf(",\"unit\":\"%s\"", unit ? unit : "");
            return;
        }
        case ControlType::Select: {
            sink.append(",\"options\":[");
            auto* options = reinterpret_cast<const char* const*>(c.aux);
            // int32_t, the type of the bound it is compared against, so a wider option count cannot wrap the counter.
            for (int32_t o = 0; o < c.max; o++) {
                if (o > 0) sink.append(",");
                // Escaped, not a raw %s: most option lists are our own literals, but the panel-card interface Select carries OS-supplied adapter descriptions. One containing a quote or a backslash would make all of /api/state invalid and blank the UI.
                sink.writeJsonString(options[o] ? options[o] : "");
            }
            sink.append("]");
            return;
        }
        case ControlType::Palette: {
            // The light domain supplies the option objects ({name, colors}) via the function pointer in `aux`, core stays palette-agnostic. Falls back to an empty array.
            sink.append(",\"options\":[");
            if (c.aux) reinterpret_cast<PaletteOptionsFn>(c.aux)(sink);
            sink.append("]");
            return;
        }
        case ControlType::Progress: {
            // The unit rides in min (see addProgress); the UI scales by it and picks KB, MB or GB itself. Braced, so the table's scope ends before the next label, which MSVC requires (C2360).
            static constexpr const char* kProgressUnitNames[] = {"B", "KiB", "count"};   // indexed by ProgressUnit
            sink.appendf(",\"total\":%lu,\"unit\":\"%s\"", static_cast<unsigned long>(c.aux),
                         kProgressUnitNames[static_cast<uint8_t>(c.min)]);
            return;
        }
        case ControlType::List: {
            // The detail an expanded row shows, as an array parallel to the summary `value`, which stays small for the collapsed list.
            const auto* src = static_cast<const ListSource*>(c.ptr);
            // Option sets shared by the rows (ListSource::writeListOptionSets), which reference them by name.
            sink.append(",\"optionSets\":{");
            if (src) src->writeListOptionSets(sink);
            sink.append("}");
            writeListDetail(sink, c);
            return;
        }
        // The longest text the buffer holds, less its terminator: the field takes it as its length and its width.
        case ControlType::Text:
        case ControlType::Password:
            if (c.max > 1) sink.appendf(",\"maxLength\":%d", static_cast<int>(c.max - 1));
            return;
        // Everything else: no extras.
        case ControlType::Bool:
        case ControlType::TextArea:
        case ControlType::ReadOnly:
        case ControlType::IPv4:
            return;
        // A button that cannot be undone asks for a second press.
        case ControlType::Button:
            if (c.aux) sink.append(",\"confirm\":true");
            return;
        // Where the module keeps its files, and which of them to offer. Both borrowed from the module (addFilePath), so the UI can list a directory without knowing what lives there.
        case ControlType::FilePath: {
            auto* pick = reinterpret_cast<const char* const*>(c.aux);
            if (!pick || !pick[0]) return;          // no picker: an editor with a fixed path
            sink.append(",\"dir\":");
            sink.writeJsonString(pick[0]);
            if (pick[1]) { sink.append(",\"ext\":"); sink.writeJsonString(pick[1]); }
            // What a NEW file starts as. Sent with the metadata rather than fetched: it is a property of the control, and it is the module that knows what a usable file holds.
            if (pick[2]) { sink.append(",\"tmpl\":"); sink.writeJsonString(pick[2]); }
            return;
        }
    }
}

bool writtenInPieces(const ControlDescriptor& c) {
    return (c.type == ControlType::List && c.ptr) || c.type == ControlType::Select ||
           (c.type == ControlType::Palette && c.aux);
}

namespace {

// One row of a list's value or its detail, its comma before it past the first; false past the last row.
bool writeRow(JsonSink& sink, const ListSource& src, ControlCursor& at, bool detail) {
    if (at.item >= src.listRowCount()) return false;
    if (at.item > 0) sink.append(",");
    const ListRow row = at.item++;
    if (detail) src.writeListRowDetail(sink, row);
    else src.writeListRow(sink, row);
    return true;
}

// One option of a select or a palette, its comma before it past the first; false past the last option.
bool writeOption(JsonSink& sink, const ControlDescriptor& c, ControlCursor& at) {
    if (c.type == ControlType::Select) {
        if (static_cast<int32_t>(at.item) >= c.max) return false;
        if (at.item > 0) sink.append(",");
        auto* options = reinterpret_cast<const char* const*>(c.aux);
        sink.writeJsonString(options[at.item] ? options[at.item] : "");
    } else {
        // The light domain writes the option it is asked for, its comma included, and nothing past the last.
        const size_t before = sink.written();
        sink.requestOption(at.item);
        reinterpret_cast<PaletteOptionsFn>(c.aux)(sink);
        sink.requestOption(-1);
        if (sink.written() == before) return false;
    }
    at.item++;
    return true;
}

// A list: `[` its rows `]`, its option sets and `"detail":[` its detail rows `]`.
bool writeListPiece(JsonSink& sink, const ControlDescriptor& c, ControlCursor& at) {
    const auto& src = *static_cast<const ListSource*>(c.ptr);
    if (at.part == 0) { sink.append("["); at = {1, 0}; return true; }
    const bool detail = at.part == 2;
    if (writeRow(sink, src, at, detail)) return true;
    sink.append("]");
    if (detail) return false;
    writeDefault(sink, c);
    sink.append(",\"optionSets\":{");
    src.writeListOptionSets(sink);
    sink.append("},\"detail\":[");
    at = {2, 0};
    return true;
}

// A select or a palette: its value and `"options":[` its options `]`.
bool writeOptionsPiece(JsonSink& sink, const ControlDescriptor& c, ControlCursor& at) {
    if (at.part == 0) {
        writeControlValue(sink, c);
        writeDefault(sink, c);
        sink.append(",\"options\":[");
        at = {1, 0};
        return true;
    }
    if (writeOption(sink, c, at)) return true;
    sink.append("]");
    return false;
}

}  // namespace

// The same bytes as writeControlValue then writeControlMetadata, cut where a row or an option ends.
bool writeControlPiece(JsonSink& sink, const ControlDescriptor& c, ControlCursor& at) {
    return c.type == ControlType::List ? writeListPiece(sink, c, at) : writeOptionsPiece(sink, c, at);
}

ApplyResult applyControlValue(const ControlDescriptor& c,
                              const char* json, const char* key,
                              ApplyPolicy policy) {
    // An absent key leaves the control as it is, since parseInt reads a missing key as 0 and would clobber a non-zero default a partial file omits.
    if (!mm::json::hasKey(json, key)) return ApplyResult::Ok;

    // Helper: clamp `v` into [lo, hi] and write to `*dst` of type T. Always returns Ok (clamping is the action, not a failure).
    auto clampInto = [](auto* dst, int v, int lo, int hi) {
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        using T = std::remove_pointer_t<decltype(dst)>;
        *dst = static_cast<T>(v);
        return ApplyResult::Ok;
    };
    switch (c.type) {
        case ControlType::Uint8: {
            int v = mm::json::parseInt(json, key);
            // Strict: out-of-range fails. Clamp: snap into [min, max].
            if (policy == ApplyPolicy::Strict && (v < c.min || v > c.max)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<uint8_t*>(c.ptr), v, c.min, c.max);
        }
        case ControlType::Uint16: {
            int v = mm::json::parseInt(json, key);
            // Strict: out-of-range fails. Clamp: snap into [min, max], whose default spans the whole uint16 range.
            if (policy == ApplyPolicy::Strict && (v < c.min || v > c.max)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<uint16_t*>(c.ptr), v, c.min, c.max);
        }
        case ControlType::Int16: {
            int v = mm::json::parseInt(json, key);
            // Strict: out-of-range fails. Clamp: snap into [min, max], which also prevents a narrowing wrap (40000 to -25536).
            if (policy == ApplyPolicy::Strict && (v < c.min || v > c.max)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<int16_t*>(c.ptr), v, c.min, c.max);
        }
        case ControlType::Int32: {
            int v = mm::json::parseInt(json, key);
            if (policy == ApplyPolicy::Strict && (v < c.min || v > c.max)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<int32_t*>(c.ptr), v, c.min, c.max);
        }
        case ControlType::Pin: {   // int8_t storage; [min,max] = valid-GPIO span
            int v = mm::json::parseInt(json, key);
            if (policy == ApplyPolicy::Strict && (v < c.min || v > c.max)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<int8_t*>(c.ptr), v, c.min, c.max);
        }
        case ControlType::Bool:
            *static_cast<bool*>(c.ptr) = mm::json::parseBool(json, key);
            return ApplyResult::Ok;
        case ControlType::Password:
            return applyPassword(c, json, key);
        case ControlType::Text:
        case ControlType::TextArea:
        case ControlType::FilePath: {
            // Every char-buffer type parses as Text, into c.max bytes, wide enough for a script source.
            size_t maxLen = static_cast<size_t>(c.max > 0 ? c.max : 16);
            // A validator sees the whole value in a scratch buffer before the write, so a rejected value leaves the stored one untouched on every write path.
            if (c.validate) {
                static constexpr size_t kScratch = 1024;   // ≥ any validated Text/TextArea/Password buffer
                // A buffer wider than the scratch is rejected rather than validated truncated; kScratch is where to grow it.
                if (maxLen > kScratch) return ApplyResult::Malformed;
                char scratch[kScratch];
                mm::json::parseString(json, key, scratch, maxLen);
                if (!c.validate(scratch)) return ApplyResult::Malformed;
                // snprintf rather than strncpy, which leaves a full buffer unterminated and which GCC flags for that.
                std::snprintf(static_cast<char*>(c.ptr), maxLen, "%s", scratch);
                return ApplyResult::Ok;
            }
            mm::json::parseString(json, key, static_cast<char*>(c.ptr), maxLen);
            return ApplyResult::Ok;
        }
        case ControlType::Select: {
            // An empty option list (c.max == 0) has no valid index at all, don't accept a value or manufacture index 0 for it. Strict rejects; Lenient leaves the control untouched.
            if (c.max == 0) return policy == ApplyPolicy::Strict ? ApplyResult::OutOfRange : ApplyResult::Ok;
            const int hi = c.max - 1;
            // A label as well as an index, so a config ports across chips whose option lists differ; an overlong label matches none.
            char label[kMaxLabel + 2] = {};   // one past the longest name, so a longer value shows as such
            mm::json::parseString(json, key, label, sizeof(label));
            const bool overlong = std::strlen(label) > kMaxLabel;
            if (label[0]) {
                auto* options = reinterpret_cast<const char* const*>(c.aux);
                if (options && !overlong) {
                    for (int i = 0; i <= hi; i++)
                        if (options[i] && std::strcmp(options[i], label) == 0)
                            return clampInto(static_cast<uint8_t*>(c.ptr), i, 0, hi);
                    // Then on the head before ", " on both sides, since a live detail after it, such as a link speed, changes.
                    const char* lsep = std::strstr(label, ", ");
                    const size_t lhead = lsep ? static_cast<size_t>(lsep - label)
                                              : std::strlen(label);
                    for (int i = 0; i <= hi; i++) {
                        if (!options[i]) continue;
                        const char* sep = std::strstr(options[i], ", ");
                        const size_t head = sep ? static_cast<size_t>(sep - options[i])
                                                : std::strlen(options[i]);
                        if (head == lhead && std::strncmp(options[i], label, head) == 0)
                            return clampInto(static_cast<uint8_t*>(c.ptr), i, 0, hi);
                    }
                }
                // A label that names no current option (a peripheral this board can't run, or one too long to be any real option) is not an error in Lenient policy. The driver keeps its default; Strict rejects it.
                if (policy == ApplyPolicy::Strict) return ApplyResult::OutOfRange;
                return ApplyResult::Ok;
            }
            int v = mm::json::parseInt(json, key);
            if (policy == ApplyPolicy::Strict && (v < 0 || v > hi)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<uint8_t*>(c.ptr), v, 0, hi);
        }
        case ControlType::Palette: {
            // An empty palette list (c.max == 0) has no valid index, reject/no-op like the Select above.
            if (c.max == 0) return policy == ApplyPolicy::Strict ? ApplyResult::OutOfRange : ApplyResult::Ok;
            const int hi = c.max - 1;
            // A name as well as an index, resolved through the options function's name request since aux is a function, not an array.
            char label[kMaxLabel + 2] = {};   // one past the longest name, so a longer value shows as such
            mm::json::parseString(json, key, label, sizeof(label));
            if (label[0] && c.aux) {
                if (std::strlen(label) <= kMaxLabel) {
                    for (int i = 0; i <= hi; i++) {
                        char name[kMaxLabel + 1] = {};
                        JsonSink sink(name, sizeof(name));
                        sink.requestName(static_cast<uint8_t>(i));
                        reinterpret_cast<PaletteOptionsFn>(c.aux)(sink);
                        if (!sink.overflowed() && std::strcmp(name, label) == 0)
                            return clampInto(static_cast<uint8_t*>(c.ptr), i, 0, hi);
                    }
                }
                return policy == ApplyPolicy::Strict ? ApplyResult::OutOfRange : ApplyResult::Ok;
            }
            int v = mm::json::parseInt(json, key);
            if (policy == ApplyPolicy::Strict && (v < 0 || v > hi)) {
                return ApplyResult::OutOfRange;
            }
            return clampInto(static_cast<uint8_t*>(c.ptr), v, 0, hi);
        }
        case ControlType::IPv4: {
            char buf[16] = {};
            mm::json::parseString(json, key, buf, sizeof(buf));
            uint8_t octets[4] = {};
            if (!parseDottedQuad(buf, octets)) return ApplyResult::Malformed;
            std::memcpy(c.ptr, octets, 4);
            return ApplyResult::Ok;
        }
        case ControlType::ReadOnly:
        case ControlType::ReadOnlyInt:
        case ControlType::Progress:
            return ApplyResult::ReadOnly;
        case ControlType::List: {
            // The source parses the array and repopulates itself, from a saved file or a state document.
            auto* src = static_cast<ListSource*>(c.ptr);
            // Propagate a parse failure (malformed / missing array) as Malformed rather than masking it as Ok, a corrupt persisted list is a real apply failure.
            if (!src) return ApplyResult::ReadOnly;   // no source bound → nothing to restore
            return src->restoreList(json, key) ? ApplyResult::Ok : ApplyResult::Malformed;
        }
        case ControlType::Button:
            // No value to store, but return Ok (NOT ReadOnly): the HTTP handler runs onControlChanged() only on a non-error apply, and onControlChanged IS the button's action. ReadOnly would 400 and swallow the click.
            return ApplyResult::Ok;
    }
    return ApplyResult::Malformed;  // unreachable; quiets -Wreturn-type
}

} // namespace mm
