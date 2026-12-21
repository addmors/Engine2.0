#pragma once
#include <string>
#include <vector>

namespace editor::detail
{
    class EditorConsole
    {
    public:
        void push(const std::string &message);
        void draw(bool &visible);

    private:
        std::vector<std::string> m_messages;
    };
}
