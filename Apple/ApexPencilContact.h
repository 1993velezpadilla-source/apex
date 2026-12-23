#pragma once

// Per-peer state on UIKit's main thread. The token identifies the UITouch only
// during contact. A lift/cancellation must not commit an unrelated hover point.
namespace apex_input
{
template <typename Token, typename Point>
class PencilContact
{
public:
    bool begin (Token id, Point pos, Point peerOrigin = {}) noexcept
    {
        if (id == Token{} || active != Token{}) return false;
        active = id;
        lastScreen = {pos.x + peerOrigin.x, pos.y + peerOrigin.y};
        return true;
    }

    bool move (Token id, Point pos, Point peerOrigin = {}) noexcept
    {
        if (id == Token{} || active != id) return false;
        lastScreen = {pos.x + peerOrigin.x, pos.y + peerOrigin.y};
        return true;
    }

    bool finish (Token id, Point& pos, Point peerOrigin = {}) noexcept
    {
        if (id == Token{} || active != id) return false;
        // mouseDrag may have moved the containing window since the last
        // sample. Project the same physical tip into its *current* bounds.
        pos = {lastScreen.x - peerOrigin.x, lastScreen.y - peerOrigin.y};
        active = {};
        return true;
    }

    bool inContact() const noexcept { return active != Token{}; }

    static bool allowHover (bool contactsDown, bool buttonDown) noexcept
    {
        return !contactsDown && !buttonDown;
    }

private:
    Token active{};
    Point lastScreen{};
};
}
