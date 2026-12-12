#pragma once

// Engine-owned generic pass entries. A material source includes this header and
// declares its pass list on the group-2 parameter block; matc specializes the
// generic entries with the material type.
#include "eos/passes/forward.slang"
#include "eos/passes/prepass.slang"
#include "eos/passes/shadow.slang"
#include "eos/passes/outline.slang"
