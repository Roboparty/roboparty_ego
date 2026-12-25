#include "roboparty/ego/ego_sdk.hpp"

#include <iostream>

int main() {
    roboparty::ego::EgoSdk sdk;
    std::cout << "roboparty_ego_sdk smoke check\n"
              << "  package_version: " << sdk.sdkPackageVersion() << "\n"
              << "  runtime_version: " << sdk.sdkRuntimeVersion() << "\n"
              << "  backend:         " << sdk.backendName() << "\n";

    auto devs = sdk.enumerateDevices(true);
    if (!devs.ok()) {
        std::cerr << "enumerateDevices error: " << devs.message << "\n";
        return 1;
    }
    std::cout << "  ego_devices:     " << devs.value.size() << "\n";
    return 0;
}
