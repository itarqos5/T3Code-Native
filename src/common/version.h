#pragma once

#include <cwchar>
#include <string>

// Negative, zero or positive as version a is older than, the same as or newer than b. Versions read
// x.y.z or x.y.z-nightly-a.b. A plain x.y.z leaves the nightly number at 0.0: it came before that
// version's nightlies.
inline int compareVersions(const std::wstring& a, const std::wstring& b) {
    int left[5] = {}, right[5] = {};
    const wchar_t* shape = L"%d.%d.%d-nightly-%d.%d";
    swscanf_s(a.c_str(), shape, &left[0], &left[1], &left[2], &left[3], &left[4]);
    swscanf_s(b.c_str(), shape, &right[0], &right[1], &right[2], &right[3], &right[4]);
    for (int i = 0; i < 5; ++i)
        if (left[i] != right[i]) return left[i] < right[i] ? -1 : 1;
    return 0;
}
