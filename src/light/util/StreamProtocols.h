#pragma once

#include <cstdint>

namespace mm {

/// The protocols a light stream travels by, in the order a select lists them: the one list the sender and the receiver both read.
enum StreamProtocol : uint8_t { kProtoArtNet, kProtoE131, kProtoDdp, kProtocolCount };

/// Each protocol under the name its standard carries, indexed by StreamProtocol: a select's option, a status line and a flow's label alike.
inline constexpr const char* kProtocolNames[kProtocolCount] = {"Art-Net", "E1.31", "DDP"};

} // namespace mm
