#include <iostream>

#include "protocol_core/version.hpp"

int main() {
    std::cout << "redoit-cli " << redoit::protocol_core::version_string() << " (stub)\n";
    return 0;
}
