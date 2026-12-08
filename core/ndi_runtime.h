#pragma once

#if defined(LIVEFORGE_NDI_TALLY)
#include <cstddef>
#include <Processing.NDI.Lib.h>

class QLibrary;

namespace LiveForgeMedia {
const NDIlib_v6 *loadNdiRuntime(QLibrary &library);
}
#endif
