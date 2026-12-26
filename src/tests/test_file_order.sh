#!/bin/sh
# Run the Windows file comparator with host shims for FILETIME and filename collation.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
mkdir -p "$root/out/tmp"
work=$(mktemp -d "$root/out/tmp/file-order.XXXXXX")
trap 'rm -rf "$work"' EXIT

cat > "$work/test.cpp" <<'CPP'
#include <cassert>
#include <cstdint>
#include <cwchar>
#include <initializer_list>

struct FILETIME { std::uint32_t dwLowDateTime, dwHighDateTime; };
namespace Helpers { enum ESorting { FS_CreationTime, FS_LastModTime, FS_Random, FS_FileSize, FS_FileName }; }
bool UseLogicalStringCompare() { return false; }
int StrCmpLogicalW(const wchar_t* a, const wchar_t* b) { return std::wcscmp(a, b); }
int _tcsicoll(const wchar_t* a, const wchar_t* b) { return std::wcscmp(a, b); }
struct CFileDesc {
    static Helpers::ESorting sm_eSorting;
    static bool sm_bSortAscending;
    FILETIME m_creationTime, m_lastModTime;
    int m_nRandomOrderNumber;
    std::int64_t m_fileSize;
    const wchar_t* m_sTitle;
    bool SortAscending(const CFileDesc&) const;
    bool operator < (const CFileDesc&) const;
};
Helpers::ESorting CFileDesc::sm_eSorting;
bool CFileDesc::sm_bSortAscending;
CPP

sed -n '/^bool CFileDesc::SortAscending(/,/^void CFileDesc::SetName(/{ /^void CFileDesc::SetName(/!p; }' \
    "$root/src/JPEGView/FileList.cpp" >> "$work/test.cpp"

cat >> "$work/test.cpp" <<'CPP'
int main() {
    const CFileDesc first{{0, 1}, {1, 0}, 1, 10, L"a.png"};
    const CFileDesc equal = first;
    const CFileDesc last{{0, 2}, {2, 0}, 2, 20, L"b.png"};
    for (auto key : {Helpers::FS_CreationTime, Helpers::FS_LastModTime, Helpers::FS_Random,
                     Helpers::FS_FileSize, Helpers::FS_FileName}) {
        CFileDesc::sm_eSorting = key;
        for (bool ascending : {true, false}) {
            CFileDesc::sm_bSortAscending = ascending;
            assert(!(first < first) && !(first < equal) && !(equal < first));
            assert((first < last) == ascending && (last < first) != ascending);
        }
    }
}
CPP
"${CXX:-c++}" -std=c++17 "$work/test.cpp" -o "$work/test"
"$work/test"
