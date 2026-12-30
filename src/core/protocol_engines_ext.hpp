#pragma once

#include "core/config.hpp"
#include "core/hid_transport.hpp"
#include "core/protocol_engines.hpp"

namespace bl::engines_ext {

// 14 套 Tier-2 共享 C++ 协议引擎（阶段 B）
ProtocolQueryResult run_hid_passive(const DeviceProtocolRule& rule, const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_logitech_centurion(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_beken_passive(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_airoha_race(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_compx_split(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_eightbitdo(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_bigbigwon_a5(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_nordic_a1(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_pmo_rdr(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_atk_bitmouse(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_atk_holtek(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_jbl_quantum(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_jabra_gnp(const HidDeviceInfo& info, bool verbose);
ProtocolQueryResult run_sxs_w910(const HidDeviceInfo& info, bool verbose);

} // namespace bl::engines_ext
