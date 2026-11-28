#pragma once

// umbrella header: core ui (renderer-agnostic). backends: strata/backend/{d3d11,d3d12,opengl,vulkan,software,null}.hpp;
// win32 input: strata/platform/win32.hpp.

#include "strata/backend/backend.hpp"
#include "strata/bidi.hpp"
#include "strata/config.hpp"
#include "strata/context.hpp"
#include "strata/datetime.hpp"
#include "strata/draw_list.hpp"
#include "strata/font.hpp"
#include "strata/frame.hpp"
#include "strata/icons.hpp"
#include "strata/input_record.hpp"
#include "strata/keybinds.hpp"
#include "strata/layout.hpp"
#include "strata/log.hpp"
#include "strata/log_queue.hpp"
#include "strata/node_editor.hpp"
#include "strata/texture.hpp"
#include "strata/themes.hpp"
#include "strata/undo.hpp"
#include "strata/types.hpp"
#include "strata/vmem.hpp"
