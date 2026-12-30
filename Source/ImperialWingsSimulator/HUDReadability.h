#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

// Canvas coordinates are logical HUD units. Keep measuring and drawing in the
// same units while imposing a floor in actual viewport pixels, not Windows DPI.
namespace ImperialHUDReadability
{
enum class FlightHints { Practice, ManualMatch, AIArm, AIPractice, AILanding, AIWait, ViewOnly };
enum class RosterRow { Selectable, Participant, Bench };
enum class RecordingHint { Start, Stop, Retry };

inline RecordingHint SelectRecordingHint(bool Recording, bool WriteFailed)
{
    if (WriteFailed) return RecordingHint::Retry;
    return Recording ? RecordingHint::Stop : RecordingHint::Start;
}

inline FlightHints SelectFlightHints(bool ReadOnly, bool Active, bool Landing, bool AutonomyAllowed, bool Armed)
{
    if (ReadOnly) return FlightHints::ViewOnly;
    if (Active && Landing) return Armed ? FlightHints::AILanding : FlightHints::AIWait;
    if (Active) return Armed ? FlightHints::AIPractice : FlightHints::AIArm;
    return AutonomyAllowed ? FlightHints::Practice : FlightHints::ManualMatch;
}

inline RosterRow SelectRosterRow(bool Active, int Id, int FirstOpponent, int Count)
{
    if (!Active) return RosterRow::Selectable;
    if (Id == 0 || (Id >= FirstOpponent && Id < FirstOpponent + Count)) return RosterRow::Participant;
    return RosterRow::Bench;
}

inline int ClockSeconds(double Seconds, bool Countdown)
{
    if (!std::isfinite(Seconds) || Seconds <= 0.) return 0;
    if (Seconds >= std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
    return static_cast<int>(Countdown ? std::ceil(Seconds) : std::floor(Seconds));
}
inline float LogicalTextSize(float Requested, float Scale)
{
    const float SafeScale = std::isfinite(Scale) && Scale > 0.f ? Scale : 1.f;
    const float SafeSize = std::isfinite(Requested) && Requested > 0.f ? Requested : 10.f;
    return std::max(SafeSize, 10.f / SafeScale);
}
template<class Character>
std::size_t PreviousCodePointLength(const Character* Value, std::size_t Length)
{
    if (!Length) return 0;
    std::size_t Next = Length - 1;
    const unsigned Last = static_cast<unsigned>(Value[Next]);
    if (Next && Last >= 0xdc00u && Last <= 0xdfffu)
    {
        const unsigned Before = static_cast<unsigned>(Value[Next - 1]);
        if (Before >= 0xd800u && Before <= 0xdbffu) --Next;
    }
    return Next;
}
}
