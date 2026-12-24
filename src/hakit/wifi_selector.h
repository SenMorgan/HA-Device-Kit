#pragma once

// Chooses among up to three configured WiFi networks (rule 10.3), without blocking and without
// ESP8266WiFiMulti. Pure: it never touches the radio.
//
//   static const hakit::WifiNetwork kNetworks[] = {{WIFI_SSID, WIFI_PASSWORD}, {WIFI_SSID_2, WIFI_PASSWORD_2}};
//   hakit::WifiSelector wifi(kNetworks, 2);
//   // loop():
//   if (wifi.poll(millis(), WiFi.status() == WL_CONNECTED)) {
//       WiFi.begin(wifi.current().ssid, wifi.current().password);
//   }
//
// Behaviour:
//  - The networks are tried in the order given (the first is the preferred one). Entries with an
//    empty SSID are skipped, so an unused second network costs nothing.
//  - An attempt that brings no link within attemptTimeoutMs fails: the network gets a penalty
//    (penaltyMs, doubled with every further failure up to maxPenaltyMs) and the first network
//    without a penalty is started. When all have one, the network whose penalty ends first.
//  - A lost link is left to the SDK's own reconnect for attemptTimeoutMs; only then is the network
//    given up. While the link is up the selector switches nothing by itself.
//  - The link is up but useless (the broker has not answered for minutes): the project calls
//    giveUp(now); the network is penalised and the next poll() starts another one.
//  - On a fallback network shouldRetryPreferred(now) turns true after retryPreferredAfterMs
//    (6 h; 0 = never). The project calls retryPreferred(now) when it is safe to drop the link
//    (nothing moves, nothing is being saved) and then WiFi.begin(current()). If the preferred
//    network does not come up, the usual timeout brings the fallback back.
//  - poll() must be called regularly; all times are compared by subtraction.

#include <stddef.h>
#include <stdint.h>

namespace hakit {

struct WifiNetwork {
    const char* ssid;
    const char* password;
};

struct WifiSelectorConfig {
    uint32_t attemptTimeoutMs = 20000;
    uint32_t penaltyMs = 60000;
    uint32_t maxPenaltyMs = 600000;
    uint32_t retryPreferredAfterMs = 21600000;         // on a fallback network; 0 disables
};

class WifiSelector {
public:
    static constexpr uint8_t kMaxNetworks = 3;

    // networks: count entries (more than three are ignored); the strings must outlive the selector.
    WifiSelector(const WifiNetwork* networks, uint8_t count, const WifiSelectorConfig& config = WifiSelectorConfig())
        : config_(config) {
        for (uint8_t i = 0; networks != nullptr && i < count && count_ < kMaxNetworks; ++i) {
            if (networks[i].ssid == nullptr || networks[i].ssid[0] == '\0') continue;
            networks_[count_] = networks[i];
            failures_[count_] = 0;
            penalisedAt_[count_] = 0;
            penalised_[count_] = false;
            ++count_;
        }
    }

    // linkUp: the station has an address. Returns true when the caller must now start a connection
    // to current() (WiFi.begin). At most one attempt runs at a time.
    [[nodiscard]] bool poll(uint32_t now, bool linkUp) {
        if (count_ == 0) return false;
        expirePenalties(now);
        switch (state_) {
            case State::Idle:
                return start(now);
            case State::Up:
                if (linkUp) {
                    if (retryWanted(now)) retryDue_ = true;        // latched: survives a clock rollover
                    return false;
                }
                state_ = State::Trying;            // the SDK reconnects on its own for a while
                startedAt_ = now;
                return false;
            case State::Trying:
                if (linkUp) {
                    state_ = State::Up;
                    upSince_ = now;
                    retryDue_ = false;
                    failures_[current_] = 0;
                    penalised_[current_] = false;
                    return false;
                }
                if (now - startedAt_ < config_.attemptTimeoutMs) return false;
                penalise(now);
                return start(now);
        }
        return false;
    }

    // The network of the running attempt or of the link; {nullptr, nullptr} before the first poll().
    const WifiNetwork& current() const { return current_ < 0 ? none_ : networks_[current_]; }
    int8_t currentIndex() const { return current_; }           // among the non-empty entries, or -1
    bool up() const { return state_ == State::Up; }
    uint8_t count() const { return count_; }                   // non-empty entries, at most three
    uint8_t failures(uint8_t index) const { return index < count_ ? failures_[index] : 0; }

    // The penalty a network carries after its failures (0 without a failure).
    uint32_t penaltyMs(uint8_t index) const {
        if (index >= count_ || failures_[index] == 0) return 0;
        uint32_t penalty = config_.penaltyMs;
        for (uint8_t i = 1; i < failures_[index] && penalty < config_.maxPenaltyMs; ++i) {
            penalty = penalty > config_.maxPenaltyMs / 2 ? config_.maxPenaltyMs : penalty * 2;
        }
        return penalty > config_.maxPenaltyMs ? config_.maxPenaltyMs : penalty;
    }

    // The current network is of no use although its link may be up (no broker for minutes), or
    // its attempt should end now: it gets a penalty and the next poll() starts another network.
    // Nothing happens before the first poll().
    void giveUp(uint32_t now) {
        if (current_ < 0 || state_ == State::Idle) return;
        penalise(now);
        state_ = State::Idle;
        retryDue_ = false;
    }

    // True on a fallback network once retryPreferredAfterMs have passed since its link came up.
    bool shouldRetryPreferred(uint32_t now) const { return retryDue_ || retryWanted(now); }

    // Leave the fallback and try the first network again. Call it only when dropping the link is
    // harmless, then call WiFi.begin(current()). Does nothing on the first network or without a link.
    void retryPreferred(uint32_t now) {
        if (state_ != State::Up || current_ <= 0) return;
        current_ = 0;
        penalised_[0] = false;
        state_ = State::Trying;
        startedAt_ = now;
        retryDue_ = false;
    }

    // Forget the running attempt (the radio was switched off, the device woke up). The next poll()
    // starts a network again. forgetPenalties also clears the failure history.
    void restart(bool forgetPenalties = false) {
        state_ = State::Idle;
        current_ = -1;
        retryDue_ = false;
        if (forgetPenalties) {
            for (uint8_t i = 0; i < count_; ++i) {
                failures_[i] = 0;
                penalised_[i] = false;
            }
        }
    }

private:
    enum class State : uint8_t { Idle, Trying, Up };

    // A penalty that is over is cleared here, so that it cannot come back after 49 days.
    void expirePenalties(uint32_t now) {
        for (uint8_t i = 0; i < count_; ++i) {
            if (penalised_[i] && now - penalisedAt_[i] >= penaltyMs(i)) penalised_[i] = false;
        }
    }

    bool retryWanted(uint32_t now) const {
        return state_ == State::Up && current_ > 0 && config_.retryPreferredAfterMs != 0 &&
               now - upSince_ >= config_.retryPreferredAfterMs;
    }

    void penalise(uint32_t now) {
        if (failures_[current_] < 255) ++failures_[current_];
        penalised_[current_] = true;
        penalisedAt_[current_] = now;
    }

    bool start(uint32_t now) {
        int8_t best = -1;
        uint32_t bestRemaining = 0;
        for (uint8_t i = 0; i < count_; ++i) {
            if (!penalised_[i]) {
                best = static_cast<int8_t>(i);
                break;
            }
            const uint32_t remaining = penaltyMs(i) - (now - penalisedAt_[i]);
            if (best < 0 || remaining < bestRemaining) {
                best = static_cast<int8_t>(i);
                bestRemaining = remaining;
            }
        }
        current_ = best;
        state_ = State::Trying;
        startedAt_ = now;
        return true;
    }

    WifiSelectorConfig config_;
    WifiNetwork networks_[kMaxNetworks] = {};
    WifiNetwork none_ = {nullptr, nullptr};
    uint32_t penalisedAt_[kMaxNetworks] = {};
    uint32_t startedAt_ = 0;
    uint32_t upSince_ = 0;
    uint8_t failures_[kMaxNetworks] = {};
    bool penalised_[kMaxNetworks] = {};
    uint8_t count_ = 0;
    int8_t current_ = -1;
    State state_ = State::Idle;
    bool retryDue_ = false;
};

}  // namespace hakit
