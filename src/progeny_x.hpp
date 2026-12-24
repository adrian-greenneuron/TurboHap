#pragma once

namespace findhap::progeny {
// Set by the launcher before entering any inference engine.
inline bool fix_x_progeny = false;
// Independent of offspring scoring, including in chromosome scope.
inline bool fix_x_orientation = false;
}
