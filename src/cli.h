// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/core.h"

namespace wallfold {

void refresh(const Config &config, const Collection &collection, const State &state);
int runCommand(const Config &config, const QStringList &args, const std::function<void()> &dismissPicker = {});

} // namespace wallfold
