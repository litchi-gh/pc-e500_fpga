// ce140f.cpp（CE-140F ディスクエミュレータ）が Windows API を使っているので、
// -I でこのヘッダを先に拾わせてスタブに差し替える。
//
// ファイル属性は「普通のファイル」として扱う。書き込みの確定（MoveFileExW）だけは
// sim/hw の CE-140F 試験のために本当に名前を変える。
//
// 既存リポジトリ側のソースは一切変更しない。
#pragma once
#include <cstdint>
#include <cstdio>

using HANDLE = void *;
using DWORD  = uint32_t;

static constexpr DWORD INVALID_FILE_ATTRIBUTES      = 0xffffffffu;
static constexpr DWORD FILE_ATTRIBUTE_REPARSE_POINT = 0x00000400u;
static constexpr DWORD FILE_ATTRIBUTE_READONLY      = 0x00000001u;
static constexpr DWORD MOVEFILE_REPLACE_EXISTING    = 0x00000001u;
static constexpr DWORD MOVEFILE_WRITE_THROUGH       = 0x00000008u;
static constexpr DWORD FILE_SHARE_READ              = 0x00000001u;
static constexpr DWORD FILE_SHARE_WRITE             = 0x00000002u;
static constexpr DWORD FILE_SHARE_DELETE            = 0x00000004u;
static constexpr DWORD OPEN_EXISTING                = 3u;
static constexpr DWORD FILE_FLAG_OPEN_REPARSE_POINT = 0x00200000u;
static constexpr DWORD FILE_FLAG_BACKUP_SEMANTICS   = 0x02000000u;
static HANDLE const    INVALID_HANDLE_VALUE         = (HANDLE)-1;

struct FILE_ATTRIBUTE_TAG_INFO { DWORD FileAttributes; DWORD ReparseTag; };
enum FILE_INFO_BY_HANDLE_CLASS { FileAttributeTagInfo = 9 };

// fs::path::value_type は Windows では wchar_t、Linux では char。どちらも受ける。
template <class C> inline DWORD GetFileAttributesW(const C *) { return 0; }
template <class C> inline HANDLE CreateFileW(const C *, DWORD, DWORD, void *, DWORD, DWORD, void *) {
    return INVALID_HANDLE_VALUE;
}
inline bool GetFileInformationByHandleEx(HANDLE, FILE_INFO_BY_HANDLE_CLASS, void *, DWORD) { return false; }
inline bool CloseHandle(HANDLE) { return true; }
inline bool IsReparseTagNameSurrogate(DWORD) { return false; }
template <class C> inline bool SetFileAttributesW(const C *, DWORD) { return true; }
// 書き込みの確定（一時ファイル → 本来の名前）。CE-140F の試験で参照側にも
// 実際に保存させるため、Linux（char のパス）では本当に名前を変える。
template <class C> inline bool MoveFileExW(const C *from, const C *to, DWORD) {
    if constexpr (sizeof(C) == 1) return std::rename(from, to) == 0;
    else return false;
}
