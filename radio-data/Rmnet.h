/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Upstream rmnet links (one netdev per QMAP mux ID) on the IPA netdev,
 * over rtnetlink, and the bits of interface setup netd does not do.
 */
#pragma once

#include <cstdint>
#include <string>

namespace gauguin::rmnet {

bool createLink(const std::string& parent, const std::string& name, uint8_t muxId,
                uint32_t flags);
bool deleteLink(const std::string& name);
bool exists(const std::string& name);
bool setUp(const std::string& name, bool up);
bool setMtu(const std::string& name, unsigned mtu);
// The framework does not configure cellular addresses, the radio side does
bool addAddress(const std::string& name, const std::string& address, int prefix);

}  // namespace gauguin::rmnet
