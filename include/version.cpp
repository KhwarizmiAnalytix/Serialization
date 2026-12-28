// SPDX-FileCopyrightText: Copyright (c) 2024 QuarismAnalytix
// SPDX-License-Identifier: MIT

#include "version.h"

namespace serialization
{
const char* version() noexcept
{
    return SERIALIZATION_VERSION_STRING;
}
}  // namespace serialization
