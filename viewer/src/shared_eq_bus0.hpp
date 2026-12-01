#pragma once

#include "aems_eq_bus.hpp"
#include "contacts_audio_stream.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/attrib_vlt.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::audio {

// RECOVERED from TU3 82490CA0/82491108/824916E8/82491180: one shared
// six-channel Sub0 -> DCl0 -> PI20 -> PI20 -> SFX Master bus. Routing code 0
// resolves it without creating a preset; code 10 and local Contacts posters
// request the first preset resolve since the current audio-half clear.
// Preset values are loaded from the user's db.big. The AemsEqBus random draw
// stream remains PROVISIONAL (local LCG, not the title-wide RandomImpl stream).
class SharedEqBus0 {
public:
    static constexpr std::size_t kFrames=256, kChannels=6;
    using Block=std::array<float,kFrames*kChannels>;
    using Producer=std::function<void(float*,std::size_t)>;
private:
    struct ProducerSlot { std::mutex mutex; Producer render; };
    struct QueuedVoice { std::vector<float> pcm; std::size_t cursor{}; };
    struct Tuning {
        std::array<std::array<float,2>,6> ranges{};
        float clip{};
        bool enabled{};
    };
    static Tuning load_tuning(const std::filesystem::path& path) {
        const auto db_shared = skate3::assets::shared_attrib_database(path); const auto& db = *db_shared;
        const auto* collection=db.find_collection(0xAA801D9FC0ADBBBFuLL,0x42DDFA3F5011BAB4uLL);
        if(!collection)throw std::runtime_error("db.big: missing retail EQ bus 0 collection");
        const auto value=[&](std::uint64_t key)->const skate3::assets::AttribValue& {
            const auto field=db.resolve_field(*collection,key);
            if(!field||!field->value)throw std::runtime_error("db.big: missing retail EQ bus 0 field");
            return *field->value;
        };
        constexpr std::array<std::array<std::uint64_t,2>,6> keys{{
            {{0x5B48CBEB3EB440D2uLL,0x2B77D4F58AF71CCFuLL}},
            {{0x7317CC02098BDFF6uLL,0x90A94DDDA5F804CBuLL}},
            {{0xF30B7500D67E206BuLL,0xB4190B5C42432FA2uLL}},
            {{0x3264F689300A522AuLL,0x1DA611DA4DE5A67AuLL}},
            {{0x54868EDE952EF581uLL,0x25853859640A3796uLL}},
            {{0x594D91B30B95483AuLL,0xCDF599CDEC9C7C64uLL}}}};
        Tuning tuning;
        for(std::size_t i=0;i<keys.size();++i)
            for(std::size_t j=0;j<2;++j){
                tuning.ranges[i][j]=value(keys[i][j]).as_float();
                if(!std::isfinite(tuning.ranges[i][j]))throw std::runtime_error("db.big: nonfinite EQ bus 0 range");
            }
        tuning.clip=value(0x2086A0CE99C39A86uLL).as_float();
        const auto& flag=value(0xC6DA68C12A3822D2uLL);
        // EA::Reflection::Bool is byte-addressed, including when its inline
        // storage is padded to four bytes: retail true is 01 00 00 00.
        tuning.enabled=!flag.raw.empty()&&flag.raw.front()!=0;
        return tuning;
    }

    std::mutex mutex_;
    AemsEqBus eq_;
    bool enabled_{}, created_{}, first_half_next_{true};
    std::list<QueuedVoice> queued_;
    std::vector<std::weak_ptr<ProducerSlot>> producers_;
    std::unique_ptr<WinMmContactsBlockOutput> output_;
    std::uint64_t rerolls_{}, posts_{};

    explicit SharedEqBus0(Tuning tuning) : eq_(tuning.ranges,tuning.clip), enabled_(tuning.enabled) {
        output_=std::make_unique<WinMmContactsBlockOutput>([this](auto& block){render(block);},"eq_bus0");
        std::cout << "EQ_BUS0 ready enabled=" << enabled_ << " clip=" << tuning.clip
                  << " shared_live=1 channels=6 frames=" << kFrames << '\n';
    }
    void resolve_locked(bool create) {
        if(!create||created_)return;
        created_=true;
        if(enabled_){
            eq_.reroll();
            ++rerolls_;
            if(rerolls_<=32){
                const auto& e=eq_.eq();
                std::cout << "EQ_BUS0 reroll=" << rerolls_ << " p1=" << e[0].freq << '/' << e[0].gain << '/' << e[0].q
                          << " p2=" << e[1].freq << '/' << e[1].gain << '/' << e[1].q << '\n';
            }
        }
    }
    void render(Block& block) {
        std::vector<std::shared_ptr<ProducerSlot>> active;
        {
            std::lock_guard lock(mutex_);
            for(auto& voice:queued_){
                const auto count=std::min(block.size(),voice.pcm.size()-voice.cursor);
                for(std::size_t i=0;i<count;++i)block[i]+=voice.pcm[voice.cursor+i];
                voice.cursor+=count;
            }
            std::erase_if(queued_,[](const QueuedVoice& v){return v.cursor==v.pcm.size();});
            std::erase_if(producers_,[](const auto& p){return p.expired();});
            active.reserve(producers_.size());
            for(auto& weak:producers_)if(auto producer=weak.lock())active.push_back(std::move(producer));
        }
        // Producers can acquire their owner lock and call resolve(). Never hold
        // the bus state lock while entering those callbacks.
        for(auto& producer:active){
            std::lock_guard lock(producer->mutex);
            if(producer->render)producer->render(block.data(),kFrames);
        }
        std::lock_guard lock(mutex_);
        eq_.process_streaming(block.data(),block.size());
    }
public:
    class ProducerRegistration {
        friend class SharedEqBus0;
        std::shared_ptr<ProducerSlot> slot_;
        explicit ProducerRegistration(std::shared_ptr<ProducerSlot> slot):slot_(std::move(slot)){}
    public:
        ProducerRegistration()=default;
        ProducerRegistration(const ProducerRegistration&)=delete;
        ProducerRegistration& operator=(const ProducerRegistration&)=delete;
        ProducerRegistration(ProducerRegistration&& other) noexcept:slot_(std::move(other.slot_)){}
        ProducerRegistration& operator=(ProducerRegistration&& other) noexcept {
            if(this!=&other){reset();slot_=std::move(other.slot_);}return *this;
        }
        void reset() {
            if(!slot_)return;
            {std::lock_guard lock(slot_->mutex);slot_->render={};}
            slot_.reset();
        }
        ~ProducerRegistration(){reset();}
    };
    static std::shared_ptr<SharedEqBus0> acquire(const std::filesystem::path& db_big) {
        static std::mutex acquire_mutex;
        static std::weak_ptr<SharedEqBus0> shared;
        std::lock_guard lock(acquire_mutex);
        if(auto bus=shared.lock())return bus;
        auto bus=std::shared_ptr<SharedEqBus0>(new SharedEqBus0(load_tuning(db_big)));
        shared=bus;return bus;
    }
    ~SharedEqBus0(){output_.reset();}
    void resolve(bool create) {std::lock_guard lock(mutex_);resolve_locked(create);}
    // Call once before event posting in each game audio frame, not per source.
    // TU3 runs both halves for dt > 20ms; otherwise its first half alternates.
    void advance_game_frame(float dt) {
        std::lock_guard lock(mutex_);
        if(dt>0.02f){created_=false;first_half_next_=true;}
        else {if(first_half_next_)created_=false;first_half_next_=!first_half_next_;}
    }
    ProducerRegistration register_producer(Producer callback) {
        if(!callback)throw std::invalid_argument("EQ bus 0 producer is empty");
        auto slot=std::make_shared<ProducerSlot>();slot->render=std::move(callback);
        {std::lock_guard lock(mutex_);producers_.push_back(slot);}
        return ProducerRegistration(std::move(slot));
    }
    // The samples are already panned to FL FR FC LFE BL BR, but not EQ filtered.
    // Copying permits a FrontendSound to render its next one-shot immediately.
    void queue_one_shot(const std::vector<float>& pcm,std::string_view label,bool create=true) {
        if(pcm.empty())return;
        if(pcm.size()%kChannels)throw std::invalid_argument("EQ bus 0 PCM is not six-channel");
        QueuedVoice voice{pcm,0};
        std::lock_guard lock(mutex_);resolve_locked(create);queued_.push_back(std::move(voice));
        if(++posts_<=32)std::cout << "EQ_BUS0 post=" << label << " frames=" << pcm.size()/kChannels << " create=" << create << '\n';
    }
    bool failed() const {return output_&&output_->failed();}
};

} // namespace skate3::viewer::audio
