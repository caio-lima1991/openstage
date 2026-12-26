// SPDX-License-Identifier: GPL-3.0-or-later
//
// OpenStage LV2 instrument.
//
// The audio thread only touches lock-free engine entry points and writes into
// preallocated atom/audio buffers.  File I/O and sfizz instance construction
// happen in the LV2 worker thread.  State save/restore uses the host-provided
// path mapping features so project files stay portable.

#include "openstage/stage_dsp.h"

#include <lv2/atom/atom.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/core/lv2_util.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>

#ifndef OPENSTAGE_LV2_URI
#  define OPENSTAGE_LV2_URI "https://openstage.audio/plugins/openstage"
#endif

#ifndef OPENSTAGE_LV2_SFZ_URI
#  define OPENSTAGE_LV2_SFZ_URI OPENSTAGE_LV2_URI "#sfzPath"
#endif

namespace {

constexpr uint32_t kPortMidiIn = 0;
constexpr uint32_t kPortNotifyOut = 1;
constexpr uint32_t kPortOutLeft = 2;
constexpr uint32_t kPortOutRight = 3;
constexpr uint32_t kPortMasterGain = 4;
constexpr uint32_t kPortCount = 71;

constexpr std::size_t kControlCount =
    static_cast<std::size_t>(kPortCount - kPortMasterGain);
constexpr uint32_t kDefaultMaxBlock = 8192;
constexpr uint32_t kMaxEngineBlock = 65536;
constexpr uint32_t kDefaultNotifyCapacity = 8192;
constexpr std::size_t kMaxPath = 4096;
constexpr std::size_t kEventScratchSize = 8192;

constexpr StageParamId kControlParams[kControlCount] = {
    STAGE_PARAM_MASTER_GAIN,
    STAGE_PARAM_SLOT_ENABLE_PIANO,
    STAGE_PARAM_SLOT_VOLUME_PIANO,
    STAGE_PARAM_SLOT_TRANSPOSE_PIANO,
    STAGE_PARAM_SLOT_KEY_LOW_PIANO,
    STAGE_PARAM_SLOT_KEY_HIGH_PIANO,
    STAGE_PARAM_ORGAN_ENABLE,
    STAGE_PARAM_ORGAN_VOLUME_DB,
    STAGE_PARAM_ORGAN_TRANSPOSE,
    STAGE_PARAM_ORGAN_KEY_LOW,
    STAGE_PARAM_ORGAN_KEY_HIGH,
    STAGE_PARAM_ORGAN_DRAWBAR_0,
    STAGE_PARAM_ORGAN_DRAWBAR_1,
    STAGE_PARAM_ORGAN_DRAWBAR_2,
    STAGE_PARAM_ORGAN_DRAWBAR_3,
    STAGE_PARAM_ORGAN_DRAWBAR_4,
    STAGE_PARAM_ORGAN_DRAWBAR_5,
    STAGE_PARAM_ORGAN_DRAWBAR_6,
    STAGE_PARAM_ORGAN_DRAWBAR_7,
    STAGE_PARAM_ORGAN_DRAWBAR_8,
    STAGE_PARAM_ORGAN_PERCUSSION,
    STAGE_PARAM_ORGAN_LESLIE_SPEED,
    STAGE_PARAM_SYNTH_ENABLE,
    STAGE_PARAM_SYNTH_VOLUME_DB,
    STAGE_PARAM_SYNTH_TRANSPOSE,
    STAGE_PARAM_SYNTH_KEY_LOW,
    STAGE_PARAM_SYNTH_KEY_HIGH,
    STAGE_PARAM_SYNTH_WAVEFORM,
    STAGE_PARAM_SYNTH_CUTOFF_HZ,
    STAGE_PARAM_SYNTH_RESONANCE,
    STAGE_PARAM_SYNTH_ATTACK_MS,
    STAGE_PARAM_SYNTH_RELEASE_MS,
    STAGE_PARAM_FX_EQ_ENABLE,
    STAGE_PARAM_FX_EQ_LOW_DB,
    STAGE_PARAM_FX_EQ_MID_DB,
    STAGE_PARAM_FX_EQ_HIGH_DB,
    STAGE_PARAM_FX_DRIVE_ENABLE,
    STAGE_PARAM_FX_DRIVE,
    STAGE_PARAM_FX_DRIVE_MIX,
    STAGE_PARAM_FX_MOD_ENABLE,
    STAGE_PARAM_FX_MOD_TYPE,
    STAGE_PARAM_FX_MOD_RATE_HZ,
    STAGE_PARAM_FX_MOD_DEPTH,
    STAGE_PARAM_FX_CHORUS_MIX,
    STAGE_PARAM_FX_DELAY_ENABLE,
    STAGE_PARAM_FX_DELAY_MIX,
    STAGE_PARAM_FX_DELAY_TIME_MS,
    STAGE_PARAM_FX_DELAY_FEEDBACK,
    STAGE_PARAM_FX_REVERB_ENABLE,
    STAGE_PARAM_FX_REVERB_MIX,
    STAGE_PARAM_FX_REVERB_ROOM_SIZE,
    STAGE_PARAM_FX_REVERB_DECAY,
    STAGE_PARAM_SYNTH_OSC2_WAVEFORM,
    STAGE_PARAM_SYNTH_OSC2_MIX,
    STAGE_PARAM_SYNTH_OSC2_SEMITONES,
    STAGE_PARAM_SYNTH_UNISON_VOICES,
    STAGE_PARAM_SYNTH_UNISON_DETUNE,
    STAGE_PARAM_SYNTH_FILTER_ENV_AMOUNT,
    STAGE_PARAM_SYNTH_FILTER_ENV_ATTACK_MS,
    STAGE_PARAM_SYNTH_FILTER_ENV_DECAY_MS,
    STAGE_PARAM_SYNTH_FILTER_ENV_SUSTAIN,
    STAGE_PARAM_SYNTH_FILTER_ENV_RELEASE_MS,
    STAGE_PARAM_SYNTH_DRIVE,
    STAGE_PARAM_SYNTH_VELOCITY_SENS,
    STAGE_PARAM_SYNTH_LFO_RATE_HZ,
    STAGE_PARAM_SYNTH_LFO_PITCH_SEMITONES,
    STAGE_PARAM_SYNTH_LFO_CUTOFF_DEPTH,
};

// All URIs are mapped once, during instantiate().  The audio thread only
// compares cached integer IDs.
struct Uris {
    explicit Uris(LV2_URID_Map* map) {
        atom_Blank = map->map(map->handle, LV2_ATOM__Blank);
        atom_Object = map->map(map->handle, LV2_ATOM__Object);
        atom_Sequence = map->map(map->handle, LV2_ATOM__Sequence);
        atom_URID = map->map(map->handle, LV2_ATOM__URID);
        atom_Path = map->map(map->handle, LV2_ATOM__Path);
        atom_String = map->map(map->handle, LV2_ATOM__String);
        atom_URI = map->map(map->handle, LV2_ATOM__URI);
        atom_Int = map->map(map->handle, LV2_ATOM__Int);
        midi_MidiEvent = map->map(map->handle, LV2_MIDI__MidiEvent);
        patch_Get = map->map(map->handle, LV2_PATCH__Get);
        patch_Set = map->map(map->handle, LV2_PATCH__Set);
        patch_property = map->map(map->handle, LV2_PATCH__property);
        patch_value = map->map(map->handle, LV2_PATCH__value);
        patch_subject = map->map(map->handle, LV2_PATCH__subject);
        sfz_path = map->map(map->handle, OPENSTAGE_LV2_SFZ_URI);
        plugin_uri = map->map(map->handle, OPENSTAGE_LV2_URI);
        bufsz_maxBlockLength =
            map->map(map->handle, LV2_BUF_SIZE__maxBlockLength);
        bufsz_sequenceSize =
            map->map(map->handle, LV2_BUF_SIZE__sequenceSize);
    }

    LV2_URID atom_Blank;
    LV2_URID atom_Object;
    LV2_URID atom_Sequence;
    LV2_URID atom_URID;
    LV2_URID atom_Path;
    LV2_URID atom_String;
    LV2_URID atom_URI;
    LV2_URID atom_Int;
    LV2_URID midi_MidiEvent;
    LV2_URID patch_Get;
    LV2_URID patch_Set;
    LV2_URID patch_property;
    LV2_URID patch_value;
    LV2_URID patch_subject;
    LV2_URID sfz_path;
    LV2_URID plugin_uri;
    LV2_URID bufsz_maxBlockLength;
    LV2_URID bufsz_sequenceSize;
};

struct WorkerResponse {
    int32_t status;
    char path[kMaxPath];
};

uint32_t read_uint_option(const LV2_Options_Option* options, LV2_URID key,
                          LV2_URID int_type, uint32_t fallback) {
    if (options == nullptr) {
        return fallback;
    }

    for (const LV2_Options_Option* option = options;
         option->key != 0 || option->value != nullptr; ++option) {
        if (option->key != key || option->value == nullptr ||
            option->type != int_type) {
            continue;
        }
        if (option->size != sizeof(int32_t)) {
            continue;
        }
        const int32_t value = *static_cast<const int32_t*>(option->value);
        if (value > 0) {
            return static_cast<uint32_t>(value);
        }
    }
    return fallback;
}

void copy_string(char* destination, std::size_t capacity,
                 const char* source) noexcept {
    if (capacity == 0) {
        return;
    }
    if (source == nullptr) {
        destination[0] = '\0';
        return;
    }
    const std::size_t length =
        std::min(std::strlen(source), capacity - 1);
    std::memcpy(destination, source, length);
    destination[length] = '\0';
}

class Plugin {
public:
    Plugin(double sample_rate, uint32_t max_block, uint32_t notify_capacity,
           LV2_URID_Map* map, const LV2_Worker_Schedule* worker,
           const Uris& uris)
        : uris_(uris),
          max_block_(std::clamp(max_block, 1u, kMaxEngineBlock)),
          notify_capacity_(std::max(notify_capacity, 64u)),
          worker_(worker) {
        engine_ = stage_create(sample_rate, max_block_);
        if (engine_ != nullptr) {
            // Safe here: instantiate() runs in the instantiation threading
            // class, and the forge only caches integer URIDs.
            lv2_atom_forge_init(&forge_, map);
        }
        control_ports_.fill(nullptr);
        last_control_.fill(0.0f);
        control_valid_.fill(false);
    }

    ~Plugin() {
        stage_destroy(engine_);
        engine_ = nullptr;
    }

    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    bool is_valid() const noexcept { return engine_ != nullptr; }

    void connect_port(uint32_t port, void* data) noexcept {
        if (port >= kPortCount) {
            return;
        }
        switch (port) {
        case kPortMidiIn:
            midi_in_ = static_cast<const LV2_Atom_Sequence*>(data);
            break;
        case kPortNotifyOut:
            notify_out_ = static_cast<LV2_Atom_Sequence*>(data);
            break;
        case kPortOutLeft:
            out_left_ = static_cast<float*>(data);
            break;
        case kPortOutRight:
            out_right_ = static_cast<float*>(data);
            break;
        default:
            if (port >= kPortMasterGain && port < kPortCount) {
                control_ports_[port - kPortMasterGain] =
                    static_cast<float*>(data);
            }
            break;
        }
    }

    void activate() noexcept {
        if (engine_ != nullptr) {
            stage_reset(engine_);
        }
        control_valid_.fill(false);
    }

    void deactivate() noexcept {}

    void run(uint32_t sample_count) noexcept {
        if (engine_ == nullptr) {
            return;
        }

        apply_controls();
        handle_messages();

        if (sample_count > 0 && out_left_ != nullptr &&
            out_right_ != nullptr) {
            uint32_t offset = 0;
            while (offset < sample_count) {
                const uint32_t chunk = std::min(sample_count - offset,
                                                max_block_);
                dispatch_midi(offset, chunk);
                stage_process(engine_, out_left_ + offset,
                              out_right_ + offset, chunk);
                offset += chunk;
            }
        }

        emit_notifications();
    }

    static LV2_Worker_Status worker_work(LV2_Handle instance,
                                         LV2_Worker_Respond_Function respond,
                                         LV2_Worker_Respond_Handle handle,
                                         uint32_t size, const void* data) {
        auto* self = static_cast<Plugin*>(instance);
        if (self == nullptr || data == nullptr || size == 0 ||
            respond == nullptr) {
            return LV2_WORKER_ERR_UNKNOWN;
        }

        // schedule_work() always passes a null-terminated path, but be
        // defensive about arbitrary host messages.
        if (std::memchr(data, '\0', size) == nullptr) {
            return LV2_WORKER_ERR_UNKNOWN;
        }

        const char* path = static_cast<const char*>(data);
        const int status = stage_load_sfz(self->engine_, path);

        WorkerResponse response{};
        response.status = status;
        copy_string(response.path, sizeof(response.path), path);

        if (status == STAGE_OK) {
            self->set_state_path(response.path);
        }

        if (respond(handle, static_cast<uint32_t>(sizeof(response)),
                    &response) != LV2_WORKER_SUCCESS) {
            return LV2_WORKER_ERR_NO_SPACE;
        }
        return LV2_WORKER_SUCCESS;
    }

    static LV2_Worker_Status worker_response(LV2_Handle instance,
                                             uint32_t size,
                                             const void* body) {
        auto* self = static_cast<Plugin*>(instance);
        if (self == nullptr || body == nullptr ||
            size < sizeof(WorkerResponse)) {
            return LV2_WORKER_ERR_UNKNOWN;
        }

        WorkerResponse response{};
        std::memcpy(&response, body, sizeof(response));
        response.path[sizeof(response.path) - 1] = '\0';

        if (response.status == STAGE_OK) {
            self->set_notification_path(response.path);
        }
        return LV2_WORKER_SUCCESS;
    }

    static LV2_State_Status state_save(
        LV2_Handle instance, LV2_State_Store_Function store,
        LV2_State_Handle handle, uint32_t flags,
        const LV2_Feature* const* features) {
        (void)flags;
        auto* self = static_cast<Plugin*>(instance);
        if (self == nullptr || store == nullptr) {
            return LV2_STATE_ERR_UNKNOWN;
        }

        char absolute_path[kMaxPath];
        if (!self->copy_state_path(absolute_path, sizeof(absolute_path)) ||
            absolute_path[0] == '\0') {
            return LV2_STATE_SUCCESS;
        }

        const auto* map_path = static_cast<const LV2_State_Map_Path*>(
            lv2_features_data(features, LV2_STATE__mapPath));
        const auto* free_path = static_cast<const LV2_State_Free_Path*>(
            lv2_features_data(features, LV2_STATE__freePath));

        char* abstract_path = nullptr;
        const char* stored_path = absolute_path;
        uint32_t state_flags = LV2_STATE_IS_POD;

        if (map_path != nullptr && map_path->abstract_path != nullptr &&
            free_path != nullptr && free_path->free_path != nullptr) {
            abstract_path = map_path->abstract_path(map_path->handle,
                                                    absolute_path);
            if (abstract_path != nullptr) {
                stored_path = abstract_path;
                state_flags |= LV2_STATE_IS_PORTABLE;
            }
        }

        const std::size_t stored_size = std::strlen(stored_path) + 1;
        const LV2_State_Status status = static_cast<LV2_State_Status>(store(
            handle, self->uris_.sfz_path, stored_path, stored_size,
            self->uris_.atom_Path, state_flags));

        if (abstract_path != nullptr) {
            free_path->free_path(free_path->handle, abstract_path);
        }
        return status;
    }

    static LV2_State_Status state_restore(
        LV2_Handle instance, LV2_State_Retrieve_Function retrieve,
        LV2_State_Handle handle, uint32_t flags,
        const LV2_Feature* const* features) {
        (void)flags;
        auto* self = static_cast<Plugin*>(instance);
        if (self == nullptr || retrieve == nullptr) {
            return LV2_STATE_ERR_UNKNOWN;
        }

        std::size_t size = 0;
        uint32_t type = 0;
        uint32_t value_flags = 0;
        const void* value =
            retrieve(handle, self->uris_.sfz_path, &size, &type, &value_flags);
        (void)value_flags;

        if (value == nullptr) {
            return LV2_STATE_SUCCESS;
        }
        if (size <= 1 || size > kMaxPath) {
            return LV2_STATE_ERR_NO_SPACE;
        }
        if (type != self->uris_.atom_Path &&
            type != self->uris_.atom_String) {
            return LV2_STATE_ERR_BAD_TYPE;
        }

        char abstract_path[kMaxPath];
        std::memcpy(abstract_path, value, size);
        abstract_path[size - 1] = '\0';

        const auto* map_path = static_cast<const LV2_State_Map_Path*>(
            lv2_features_data(features, LV2_STATE__mapPath));
        const auto* free_path = static_cast<const LV2_State_Free_Path*>(
            lv2_features_data(features, LV2_STATE__freePath));

        char* absolute_path = nullptr;
        const char* path = abstract_path;
        if (map_path != nullptr && map_path->absolute_path != nullptr &&
            free_path != nullptr && free_path->free_path != nullptr) {
            absolute_path = map_path->absolute_path(map_path->handle,
                                                    abstract_path);
            if (absolute_path != nullptr) {
                path = absolute_path;
            }
        }

        const int status = stage_load_sfz(self->engine_, path);
        if (status == STAGE_OK) {
            self->set_state_path(path);
            self->set_notification_path(path);
        }

        if (absolute_path != nullptr) {
            free_path->free_path(free_path->handle, absolute_path);
        }

        return status == STAGE_OK ? LV2_STATE_SUCCESS
                                  : LV2_STATE_ERR_UNKNOWN;
    }

    static const void* extension_data(const char* uri) {
        if (std::strcmp(uri, LV2_WORKER__interface) == 0) {
            return &worker_interface_;
        }
        if (std::strcmp(uri, LV2_STATE__interface) == 0) {
            return &state_interface_;
        }
        return nullptr;
    }

private:
    void apply_controls() noexcept {
        for (std::size_t index = 0; index < kControlCount; ++index) {
            const float* port = control_ports_[index];
            if (port == nullptr) {
                continue;
            }
            const float value = *port;
            if (!std::isfinite(value)) {
                continue;
            }
            if (control_valid_[index] && value == last_control_[index]) {
                continue;
            }
            const uint32_t param = static_cast<uint32_t>(kControlParams[index]);
            if (stage_set_param(engine_, param, value)) {
                last_control_[index] = value;
                control_valid_[index] = true;
            }
        }
    }

    bool is_path_atom(const LV2_Atom& atom) const noexcept {
        return atom.size > 0 &&
               (atom.type == uris_.atom_Path ||
                atom.type == uris_.atom_String ||
                atom.type == uris_.atom_URI);
    }

    void handle_messages() noexcept {
        if (midi_in_ == nullptr ||
            midi_in_->atom.type != uris_.atom_Sequence) {
            return;
        }

        LV2_ATOM_SEQUENCE_FOREACH(midi_in_, event) {
            const uint32_t type = event->body.type;
            if (type != uris_.atom_Object && type != uris_.atom_Blank) {
                continue;
            }
            if (event->body.size < sizeof(LV2_Atom_Object_Body)) {
                continue;
            }

            const auto* object =
                reinterpret_cast<const LV2_Atom_Object*>(&event->body);

            if (object->body.otype == uris_.patch_Set) {
                const LV2_Atom* subject = nullptr;
                const LV2_Atom* property = nullptr;
                const LV2_Atom* value = nullptr;
                lv2_atom_object_get(object, uris_.patch_subject, &subject,
                                    uris_.patch_property, &property,
                                    uris_.patch_value, &value, 0u);

                // A patch:Set must target this plugin (when a subject is
                // given).  Some hosts omit the subject entirely, so only
                // reject an explicitly different subject.
                if (subject != nullptr) {
                    const bool valid_subject =
                        subject->type == uris_.atom_URID &&
                        subject->size == sizeof(uint32_t) &&
                        *static_cast<const uint32_t*>(
                            LV2_ATOM_BODY_CONST(subject)) == uris_.plugin_uri;
                    if (!valid_subject) {
                        continue;
                    }
                }

                if (property == nullptr || value == nullptr ||
                    property->type != uris_.atom_URID ||
                    property->size != sizeof(uint32_t) ||
                    value->size > kMaxPath) {
                    continue;
                }

                const uint32_t key =
                    *static_cast<const uint32_t*>(LV2_ATOM_BODY_CONST(property));
                if (key != uris_.sfz_path || !is_path_atom(*value)) {
                    continue;
                }

                const char* path =
                    static_cast<const char*>(LV2_ATOM_BODY_CONST(value));
                const std::size_t length =
                    std::min<std::size_t>(value->size, kMaxPath - 1);
                std::memcpy(pending_path_, path, length);
                pending_path_[length] = '\0';
                load_requested_ = true;
            } else if (object->body.otype == uris_.patch_Get) {
                const LV2_Atom* property = nullptr;
                lv2_atom_object_get(object, uris_.patch_property, &property,
                                    0u);

                bool wants_sfz_path = property == nullptr;
                if (property != nullptr &&
                    property->type == uris_.atom_URID &&
                    property->size == sizeof(uint32_t)) {
                    const uint32_t key = *static_cast<const uint32_t*>(
                        LV2_ATOM_BODY_CONST(property));
                    wants_sfz_path = key == uris_.sfz_path;
                }
                if (wants_sfz_path && notify_path_[0] != '\0') {
                    notify_pending_ = true;
                }
            }
        }

        if (!load_requested_ || pending_path_[0] == '\0') {
            return;
        }
        if (worker_ == nullptr || worker_->schedule_work == nullptr) {
            return;
        }

        // The worker may fail when its queue is full.  Keep the request so
        // that it is retried on the next run() instead of losing the load.
        const std::size_t length = std::strlen(pending_path_) + 1;
        if (worker_->schedule_work(worker_->handle,
                                   static_cast<uint32_t>(length),
                                   pending_path_) == LV2_WORKER_SUCCESS) {
            load_requested_ = false;
        }
    }

    void dispatch_midi(uint32_t start, uint32_t count) noexcept {
        if (midi_in_ == nullptr ||
            midi_in_->atom.type != uris_.atom_Sequence) {
            return;
        }

        const int64_t begin = static_cast<int64_t>(start);
        const int64_t end = static_cast<int64_t>(start + count);

        LV2_ATOM_SEQUENCE_FOREACH(midi_in_, event) {
            if (event->body.type != uris_.midi_MidiEvent) {
                continue;
            }
            const int64_t frame = event->time.frames;
            if (frame < begin || frame >= end) {
                continue;
            }
            const uint32_t offset = static_cast<uint32_t>(frame - begin);
            const auto* data =
                static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&event->body));
            stage_push_midi(engine_, offset, data, event->body.size);
        }
    }

    bool append_patch_set(const char* path) noexcept {
        LV2_Atom_Forge forge = forge_;
        lv2_atom_forge_set_buffer(&forge, event_scratch_.data(),
                                  event_scratch_.size());

        const LV2_Atom_Forge_Ref time_ref =
            lv2_atom_forge_frame_time(&forge, 0);
        LV2_Atom_Forge_Frame object_frame;
        const LV2_Atom_Forge_Ref object_ref = lv2_atom_forge_object(
            &forge, &object_frame, uris_.plugin_uri, uris_.patch_Set);
        if (time_ref == 0 || object_ref == 0) {
            return false;
        }

        const bool wrote_properties =
            lv2_atom_forge_key(&forge, uris_.patch_subject) != 0 &&
            lv2_atom_forge_urid(&forge, uris_.plugin_uri) != 0 &&
            lv2_atom_forge_key(&forge, uris_.patch_property) != 0 &&
            lv2_atom_forge_urid(&forge, uris_.sfz_path) != 0 &&
            lv2_atom_forge_key(&forge, uris_.patch_value) != 0 &&
            lv2_atom_forge_path(
                &forge, path,
                static_cast<uint32_t>(std::strlen(path))) != 0;

        lv2_atom_forge_pop(&forge, &object_frame);
        if (!wrote_properties) {
            return false;
        }

        const uint32_t total = forge.offset;
        if (total == 0) {
            return false;
        }
        const uint32_t padded = lv2_atom_pad_size(total);
        const std::size_t used =
            sizeof(LV2_Atom) + notify_out_->atom.size;
        if (used + padded > notify_capacity_) {
            return false;
        }

        uint8_t* destination = reinterpret_cast<uint8_t*>(notify_out_) + used;
        std::memcpy(destination, event_scratch_.data(), total);
        if (padded > total) {
            std::memset(destination + total, 0, padded - total);
        }
        notify_out_->atom.size += padded;
        return true;
    }

    void emit_notifications() noexcept {
        if (notify_out_ == nullptr) {
            return;
        }

        LV2_Atom_Forge forge = forge_;
        lv2_atom_forge_set_buffer(&forge,
                                  reinterpret_cast<uint8_t*>(notify_out_),
                                  notify_capacity_);
        LV2_Atom_Forge_Frame sequence_frame;
        if (lv2_atom_forge_sequence_head(&forge, &sequence_frame, 0) == 0) {
            return;
        }

        if (notify_pending_) {
            // Clear the flag even if the host buffer is too small: retrying a
            // notification that can never fit would only waste cycles.
            append_patch_set(notify_path_);
            notify_pending_ = false;
        }

        lv2_atom_forge_pop(&forge, &sequence_frame);
    }

    bool copy_state_path(char* destination,
                         std::size_t capacity) const noexcept {
        std::lock_guard<std::mutex> lock(state_mutex_);
        copy_string(destination, capacity, state_path_);
        return true;
    }

    void set_state_path(const char* path) noexcept {
        std::lock_guard<std::mutex> lock(state_mutex_);
        copy_string(state_path_, sizeof(state_path_), path);
    }

    void set_notification_path(const char* path) noexcept {
        copy_string(notify_path_, sizeof(notify_path_), path);
        notify_pending_ = true;
    }

    static const inline LV2_Worker_Interface worker_interface_ = {
        Plugin::worker_work,
        Plugin::worker_response,
        nullptr,
    };

    static const inline LV2_State_Interface state_interface_ = {
        Plugin::state_save,
        Plugin::state_restore,
    };

    Uris uris_;
    uint32_t max_block_;
    uint32_t notify_capacity_;
    const LV2_Worker_Schedule* worker_;

    StageEngine* engine_{nullptr};
    LV2_Atom_Forge forge_{};

    const LV2_Atom_Sequence* midi_in_{nullptr};
    LV2_Atom_Sequence* notify_out_{nullptr};
    float* out_left_{nullptr};
    float* out_right_{nullptr};
    std::array<float*, kControlCount> control_ports_{};
    std::array<float, kControlCount> last_control_{};
    std::array<bool, kControlCount> control_valid_{};

    char pending_path_[kMaxPath]{};
    char notify_path_[kMaxPath]{};
    bool notify_pending_{false};
    bool load_requested_{false};
    std::array<uint8_t, kEventScratchSize> event_scratch_{};

    mutable std::mutex state_mutex_;
    char state_path_[kMaxPath]{};
};

} // namespace

namespace {

LV2_Handle instantiate(const LV2_Descriptor* descriptor, double sample_rate,
                       const char* bundle_path,
                       const LV2_Feature* const* features) {
    (void)descriptor;
    (void)bundle_path;

    auto* map = static_cast<LV2_URID_Map*>(
        lv2_features_data(features, LV2_URID__map));
    auto* unmap = static_cast<const LV2_URID_Unmap*>(
        lv2_features_data(features, LV2_URID__unmap));
    auto* worker = static_cast<const LV2_Worker_Schedule*>(
        lv2_features_data(features, LV2_WORKER__schedule));

    if (map == nullptr || map->map == nullptr || worker == nullptr ||
        worker->schedule_work == nullptr) {
        return nullptr;
    }

    const Uris uris(map);

    // The unmap feature is optional, but if the host provides it, use it once
    // to verify that our mapped URIs round-trip correctly.
    if (unmap != nullptr && unmap->unmap != nullptr &&
        unmap->unmap(unmap->handle, uris.sfz_path) == nullptr) {
        return nullptr;
    }

    uint32_t max_block = kDefaultMaxBlock;
    uint32_t notify_capacity = kDefaultNotifyCapacity;

    const auto* options = static_cast<const LV2_Options_Option*>(
        lv2_features_data(features, LV2_OPTIONS__options));
    max_block = read_uint_option(options, uris.bufsz_maxBlockLength,
                                 uris.atom_Int, kDefaultMaxBlock);
    notify_capacity = read_uint_option(options, uris.bufsz_sequenceSize,
                                       uris.atom_Int, kDefaultNotifyCapacity);

    try {
        auto* plugin = new Plugin(sample_rate, max_block, notify_capacity, map,
                                  worker, uris);
        if (!plugin->is_valid()) {
            delete plugin;
            return nullptr;
        }
        return plugin;
    } catch (...) {
        return nullptr;
    }
}

void connect_port(LV2_Handle instance, uint32_t port, void* data) {
    auto* plugin = static_cast<Plugin*>(instance);
    if (plugin != nullptr) {
        plugin->connect_port(port, data);
    }
}

void activate(LV2_Handle instance) {
    auto* plugin = static_cast<Plugin*>(instance);
    if (plugin != nullptr) {
        plugin->activate();
    }
}

void run(LV2_Handle instance, uint32_t sample_count) {
    auto* plugin = static_cast<Plugin*>(instance);
    if (plugin != nullptr) {
        plugin->run(sample_count);
    }
}

void deactivate(LV2_Handle instance) {
    auto* plugin = static_cast<Plugin*>(instance);
    if (plugin != nullptr) {
        plugin->deactivate();
    }
}

void cleanup(LV2_Handle instance) {
    delete static_cast<Plugin*>(instance);
}

const void* extension_data(const char* uri) {
    return Plugin::extension_data(uri);
}

const LV2_Descriptor kDescriptor = {
    OPENSTAGE_LV2_URI,
    instantiate,
    connect_port,
    activate,
    run,
    deactivate,
    cleanup,
    extension_data,
};

} // namespace

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index) {
    return index == 0 ? &kDescriptor : nullptr;
}
