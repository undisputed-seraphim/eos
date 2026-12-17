#pragma once

#if defined(EOS_TRACY) && EOS_TRACY
#include <tracy/Tracy.hpp>
#define EOS_TRACY_ZONE(name) ZoneScopedN(name)
#define EOS_TRACY_FRAME() FrameMark
#else
#define EOS_TRACY_ZONE(name) ((void)0)
#define EOS_TRACY_FRAME() ((void)0)
#endif
