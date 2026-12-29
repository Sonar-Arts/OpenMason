// What a document needs of the game that runs it: the contracts and draw providers it declares, each with a button that takes it away, and lists of what the
// game has besides, which are declared at its newest version. Without a contract a document reads no data of the host and calls none of its actions.
// Java: HostContractsSection.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

void draw_host_contracts(Shared& s);

}  // namespace mason::editor::uiwork
