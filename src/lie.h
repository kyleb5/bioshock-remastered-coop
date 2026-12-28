// Where the body of a downed friend lies: out of the walls next to it, turned or moved
// as little as will do, so that all of it can be seen and reached.
#pragma once
#include <cmath>

struct Lay { float turn = 0, ahead = 0, right = 0; };  // radians, then units, seen from the way it faces after the turn

// How far the lying body goes from its middle, with a little to spare.
constexpr float kLiesAhead = 100, kLiesBehind = 54, kLiesAside = 61;

// `room(angle, ahead, right)`: how far it is open that way, from a point that far from
// the middle, the angle and the point seen from the way the body faced at first.
template <class Room> Lay LayOut(Room room)
{
    constexpr float kTurn = 3.14159265f / 8, kHalf = 3.14159265f;
    const auto into = [](float front, float behind, float needFront, float needBehind) {
        if (front >= needFront && behind >= needBehind) return 0.0f;
        if (front + behind < needFront + needBehind) return (front - needFront - behind + needBehind) / 2;
        return front < needFront ? front - needFront : needBehind - behind;
    };
    Lay best;
    float most = -1;
    for (int i = 0; i < 16; ++i) {  // 0, a little right, a little left, more right ...
        const float turn = kTurn * ((i + 1) / 2) * (i % 2 ? 1 : -1);
        const float front = room(turn, 0.0f, 0.0f), behind = room(turn + kHalf, 0.0f, 0.0f);
        Lay l;
        l.turn = turn, l.ahead = into(front, behind, kLiesAhead, kLiesBehind);
        const float x = l.ahead * std::cos(turn), y = l.ahead * std::sin(turn);
        // Aside at the middle, at the head and at the feet: a corner may stick out there.
        float right = 1e9f, left = 1e9f;
        for (float along : {0.0f, kLiesAhead * 0.8f, -kLiesBehind * 0.8f}) {
            const float px = x + along * std::cos(turn), py = y + along * std::sin(turn);
            const float r = room(turn + kHalf / 2, px, py), m = room(turn - kHalf / 2, px, py);
            right = r < right ? r : right, left = m < left ? m : left;
        }
        l.right = into(right, left, kLiesAside, kLiesAside);
        // And from its middle there, is all of its outline in the open?
        const float mx = x - l.right * std::sin(turn), my = y + l.right * std::cos(turn);
        float lacks = 0;
        for (float along : {kLiesAhead, 0.0f, -kLiesBehind}) for (float side : {kLiesAside, 0.0f, -kLiesAside}) {
            const float far_ = std::hypot(along, side);
            if (far_ > 0) lacks += std::fmax(0.0f, far_ - 1 - room(turn + std::atan2(side, along), mx, my));
        }
        if (lacks <= 0) return l;
        if (most < 0 || lacks < most - 1) most = lacks, best = l;
    }
    return best;
}
