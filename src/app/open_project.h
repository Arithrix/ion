#pragma once

#include <string>

namespace ion {
class Session;
// The project as it is now: open in the program, in an autosave, or saved.
// `recover` false leaves an autosave for the player to decide about.
void openProject(Session& session, const std::string& name, bool recover = true);
}  // namespace ion
