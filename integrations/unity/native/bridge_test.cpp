// SPDX-License-Identifier: MIT
#include "bridge.h"
#include <limits>

int main() {
    const double a[] = {1, 2, 3}, b[] = {4, 5, 6};
    double out[] = {0, 0, 0}, dot = 0;
    if (oh_unity_abi_version() != 1) return 1;
    if (oh_unity_dot(a, b, 3, &dot) || dot != 32) return 2;
    if (oh_unity_add(a, b, out, 3) || out[0] != 5 || out[1] != 7 || out[2] != 9) return 3;
    if (oh_unity_dot(nullptr, b, 3, &dot) == 0) return 4;
    if (oh_unity_dot(a, b, OH_UNITY_MAX_ELEMENTS + 1, &dot) == 0) return 5;
    if (oh_unity_dot(a, b, 0, &dot) == 0) return 6;
    if (oh_unity_add(out, b, out, 3) == 0 || oh_unity_dot(out, b, 3, out + 1) == 0) return 7;
    const double bad[] = {std::numeric_limits<double>::quiet_NaN(), 2, 3};
    if (oh_unity_dot(bad, b, 3, &dot) == 0 || dot != 32) return 8;
    if (oh_unity_add(bad, b, out, 3) == 0 || out[0] != 5) return 9;
    return 0;
}
