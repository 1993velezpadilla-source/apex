#pragma once

// Per-peer state on UIKit's main thread. The token identifies the UITouch only
// during contact. A lift/cancellation must not commit an unrelated hover point.
namespace apex_input
{
template <typename Token, typename Point>
class PencilContact
{
public:
    bool begin (Token id, Point pos) noexcept
    {
        if (id == Token{} || active != Token{}) return false;
        active = id;
        last = pos;
        return true;
    }

    bool move (Token id, Point pos) noexcept
    {
        if (id == Token{} || active != id) return false;
        last = pos;
        return true;
    }

    bool finish (Token id, Point& pos) noexcept
    {
        if (id == Token{} || active != id) return false;
        pos = last;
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
    Point last{};
};
}
