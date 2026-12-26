#pragma once

#include <array>
#include <cstdint>

namespace freqout
{

enum class FeedbackType : int
{
    Sub = 0,
    First = 1,
    Second = 2,
    Third = 3,
    Fifth = 4,
    NatLow = 5,
    NatHi = 6,
    Count = 7
};

inline constexpr int kNumFeedbackTypes = static_cast<int>(FeedbackType::Count);

inline const char* getFeedbackTypeName(FeedbackType type) noexcept
{
    switch (type)
    {
        case FeedbackType::Sub:    return "SUB";
        case FeedbackType::First:  return "1ST";
        case FeedbackType::Second: return "2ND";
        case FeedbackType::Third:  return "3RD";
        case FeedbackType::Fifth:  return "5TH";
        case FeedbackType::NatLow: return "NAT LOW";
        case FeedbackType::NatHi:  return "NAT HI";
        default:                   return "NAT HI";
    }
}

struct ParametersSnapshot
{
    FeedbackType type = FeedbackType::NatHi;
    float gain = 0.65f;       // [0, 1] feedback level & bloom intensity
    float onset = 0.35f;      // [0, 1] swell onset time (0 = fast ~35ms, 1 = slow ~2.5s)
    bool dryOn = true;        // true = dry + feedback, false = feedback only
    bool momentary = false;   // false = latching, true = momentary hold
    bool active = true;       // pedal engaged state (effective after latching/momentary logic)
};

} // namespace freqout
