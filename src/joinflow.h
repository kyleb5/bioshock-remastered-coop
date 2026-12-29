#pragma once
// What the joining player is shown, from pressing JOIN (or accepting an invite)
// until they stand in the host's level. No game or Steam access in here.
#include <cstdint>
#include <string>

enum class Fail : uint8_t {
    None, NoGame, WrongPassword, OtherVersion, Full, Closed, Refused, Steam, SteamSilent, NoAnswer,
    HostLeft, Lost, Damaged, HostSave, Backup, Load, GameBuild, YouOlder, FriendOlder, kCount
};

struct FailText { const char* title; const char* help; };
inline FailText Explain(Fail f)
{
    static const FailText texts[] = {
        {"", ""},
        {"No game found", "Check the password with your friend, and that they are hosting."},
        {"Wrong password", "The host's game refused the password. Type it again."},
        {"Different mod versions", "You and your friend need the same version of the co-op mod."},
        {"The game is full", "Someone has already joined your friend."},
        {"That game has closed", "Ask your friend to host again, then send a new invite."},
        {"Steam did not let you in", "Ask your friend for a new invite, or use the password."},
        {"Steam is not available", "Check that Steam is running and online, then try again."},
        {"Steam did not answer", "Your internet or Steam may be down. Try again in a moment."},
        {"Failed to connect", "Your friend's game did not answer. Both of you: check your internet."},
        {"The host left", "Your friend stopped hosting before you got in."},
        {"Connection lost", "The connection dropped while joining. Try again."},
        {"The level arrived damaged", "Try joining again."},
        {"The host's game could not share its level", "Ask your friend to walk somewhere quiet and try again."},
        {"Your saves could not be backed up", "Nothing was loaded or changed. Check your free disk space."},
        {"The level did not load", "Go to the main menu and try joining again."},
        {"This game version is not supported", "The co-op mod was made for a different BioShock Remastered update."},
        {"Your co-op mod is out of date", "Your friend has a newer version. Install the newest one, then join again."},
        {"Your friend's co-op mod is out of date", "You have a newer version. Your friend needs to install the newest one."},
    };
    static_assert(sizeof texts / sizeof *texts == static_cast<size_t>(Fail::kCount), "one text for each");
    return texts[f < Fail::kCount ? static_cast<size_t>(f) : 0];
}

enum class HostNotice : uint8_t { None, NotInLevel, Busy, Saving, CannotSave, LoadingSave };

struct JoinInput {
    uint32_t attempt = 0;       // goes up with each try
    bool searching = false, entering = false, inLobby = false, connected = false;
    int percent = -1;           // of the level received
    HostNotice notice = HostNotice::None;
    bool loadWaiting = false;   // received; the game is not ready to load yet
    bool loading = false, arrived = false;
    Fail fail = Fail::None;
    int detail = 0;             // Steam's own result number, for the log
    std::string host;
};

struct JoinFlow {
    enum Phase { Idle, Searching, Entering, Contacting, Waiting, Receiving, Preparing, Loading, Joined, Failed };
    Phase phase = Idle;
    Fail why = Fail::None;
    Phase failedIn = Idle;
    int detail = 0, percent = 0;
    HostNotice notice = HostNotice::None;
    uint32_t attempt = 0;
    uint64_t began = 0, since = 0, movedAt = 0;  // the last: when more of the level came
    std::string host;

    static const char* Name(Phase p)
    {
        static const char* const names[] = {"idle", "searching", "entering", "contacting the host", "waiting for the host",
                                            "receiving the level", "getting ready", "loading", "joined", "failed"};
        return names[p];
    }
    bool Busy() const { return phase > Idle && phase < Joined; }

    // True when the phase changed.
    bool Step(uint64_t now, const JoinInput& in)
    {
        constexpr uint64_t kAnswer = 25000, kLoad = 240000, kStill = 150000;
        Phase before = phase;
        if (in.attempt != attempt) {
            *this = JoinFlow();
            attempt = in.attempt;
            began = since = now;
            phase = Searching;
            before = Idle;
        }
        if (!Busy()) return phase != before;
        if (!in.host.empty()) host = in.host;
        if (in.percent >= 0 && (in.percent != percent || phase != Receiving)) movedAt = now;
        if (in.percent >= 0) percent = in.percent;
        notice = in.notice;

        Phase next = phase;
        if (in.arrived) next = Joined;
        else if (in.fail != Fail::None) return End(now, in.fail, in.detail);
        else if (in.loading) next = Loading;
        else if (in.loadWaiting) next = Preparing;
        else if (phase >= Contacting && !in.inLobby) return End(now, Fail::Lost, in.detail);
        else if (in.percent >= 0) next = Receiving;
        else if (in.connected) next = notice == HostNotice::CannotSave ? Failed : phase == Receiving ? Receiving : Waiting;
        else if (phase >= Waiting) return End(now, Fail::Lost, in.detail);
        else if (in.inLobby) next = Contacting;
        else if (in.entering) next = Entering;
        if (next == Failed) return End(now, Fail::HostSave, 0);
        if (next == Contacting && phase == Contacting && now - since > kAnswer) return End(now, Fail::NoAnswer, 0);
        if (next == Receiving && phase == Receiving && now - movedAt > kStill) return End(now, Fail::Lost, 0);
        if (next == Loading && phase == Loading && now - since > kLoad) return End(now, Fail::Load, 0);
        if (next != phase) {
            phase = next;
            since = now;
        }
        return phase != before;
    }

    bool End(uint64_t now, Fail f, int number)
    {
        failedIn = phase;
        phase = Failed;
        since = now;
        why = f;
        detail = number;
        return true;
    }

    std::string Line() const
    {
        std::string who = host.empty() ? "your friend" : host;
        switch (phase) {
        case Searching: return "Looking for your friend's game...";
        case Entering: return "Entering your friend's game...";
        case Contacting: return "Connecting...";
        case Waiting:
            if (notice == HostNotice::NotInLevel) return "Waiting for " + who + " to start playing...";
            if (notice == HostNotice::Busy) return "Waiting for a good moment in " + who + "'s game...";
            return "Getting " + who + "'s level ready...";
        case Receiving: return "Downloading " + who + "'s level...  " + std::to_string(percent) + "%";
        case Preparing: return "Waiting for the game to be ready...";
        case Loading: return "Joining " + who + "...";
        case Failed: return Explain(why).help;
        default: return "";
        }
    }
    std::string Code() const
    {
        std::string n = std::to_string(static_cast<int>(why));
        return "Error BC-" + std::string(n.size() < 2 ? "0" : "") + n + (detail ? "-" + std::to_string(detail) : "");
    }
};
