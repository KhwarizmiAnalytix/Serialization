// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#include "version.h"

namespace serialization
{
const char* version() noexcept
{
    return SERIALIZATION_VERSION_STRING;
}
}  // namespace serialization
