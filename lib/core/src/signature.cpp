#include "mc/core/signature.hpp"

namespace mc {

Signature make_empty_signature(MachineState state) {
    Signature signature;
    signature.state = state;
    return signature;
}

}  // namespace mc
