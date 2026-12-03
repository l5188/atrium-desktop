#include "win32_path.h"

#include "shell/jump_list.h"

#include <gtest/gtest.h>

#include <string>

using namespace atrium;

namespace {

TEST(Win32PathTest, FoldCase)
{
    EXPECT_TRUE(FoldCase(L"").empty()) << "empty string stays empty";
    EXPECT_EQ(FoldCase(L"C:\\Program Files\\Atrium\\Atrium.EXE"), L"c:\\program files\\atrium\\atrium.exe") << "ASCII path folds to lowercase";
    EXPECT_EQ(FoldCase(L"ÄÖÜ"), L"äöü") << "non-ASCII Latin letters fold to lowercase";
    EXPECT_EQ(FoldCase(L"АБВГД"), L"абвгд") << "Cyrillic letters fold to lowercase";
}

TEST(Win32PathTest, ModuleAndProcessImagePaths)
{
    const std::wstring self = ModulePath();
    EXPECT_FALSE(self.empty()) << "ModulePath returns a non-empty path";
    EXPECT_TRUE(FoldCase(self).ends_with(L".exe")) << "ModulePath of test executable ends in .exe";
    EXPECT_EQ(FoldCase(ProcessImagePath(GetCurrentProcessId())), FoldCase(self)) << "ProcessImagePath(pid) matches ModulePath()";
    EXPECT_EQ(FoldCase(ProcessImagePath(GetCurrentProcess())), FoldCase(self)) << "ProcessImagePath(HANDLE) matches ModulePath()";
    EXPECT_TRUE(ProcessImagePath(HANDLE{}).empty()) << "ProcessImagePath(null) returns empty";
}

TEST(Win32PathTest, IsRemotePath)
{
    wchar_t winDir[MAX_PATH]{};
    const UINT winDirLen = GetWindowsDirectoryW(winDir, MAX_PATH);
    ASSERT_GE(winDirLen, 2u) << "GetWindowsDirectoryW returns a drive-rooted path";
    ASSERT_LT(winDirLen, UINT(MAX_PATH)) << "GetWindowsDirectoryW returns a drive-rooted path";
    ASSERT_EQ(winDir[1], L':') << "GetWindowsDirectoryW returns a drive-rooted path";
    const std::wstring sysDir(winDir, winDirLen);
    const wchar_t sysDrive = sysDir[0];
    const wchar_t lowerDrive = FoldCase(std::wstring(1, sysDrive))[0];
    EXPECT_TRUE(IsRemotePath(L"\\\\server\\share\\file.txt")) << "UNC path is remote";
    EXPECT_TRUE(IsRemotePath(L"\\\\?\\UNC\\server\\share\\file.txt")) << "extended uppercase UNC path is remote";
    EXPECT_TRUE(IsRemotePath(L"\\\\?\\unc\\server\\share")) << "extended lowercase UNC path is remote";
    EXPECT_FALSE(IsRemotePath(std::wstring(L"\\\\?\\") + sysDrive + L":\\Windows\\System32")) << "extended fixed drive backslash path is local";
    EXPECT_FALSE(IsRemotePath(std::wstring(L"\\\\?\\") + lowerDrive + L":/Users/test")) << "extended fixed drive forward-slash path is local";
    EXPECT_FALSE(IsRemotePath(std::wstring(L"\\\\.\\") + sysDrive + L":\\Windows\\System32")) << "device-namespace fixed drive path is local";
    EXPECT_FALSE(IsRemotePath(sysDir + L"\\System32")) << "regular fixed drive path is local";
    EXPECT_FALSE(IsRemotePath(L"\\\\.\\PhysicalDrive0")) << "device namespace path is not remote";
    EXPECT_FALSE(IsRemotePath(L"\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\file.txt")) << "volume GUID path is not remote";
    EXPECT_FALSE(IsRemotePath(L"")) << "empty path is not remote";
}

TEST(Win32PathTest, ParentDirectoryPath)
{
    EXPECT_EQ(ParentDirectoryPath(L"C:\\a.exe"), L"C:\\") << "ParentDirectoryPath preserves standard drive root backslash";
    EXPECT_EQ(ParentDirectoryPath(L"E:/b.exe"), L"E:/") << "ParentDirectoryPath preserves forward-slash drive root";
    EXPECT_EQ(ParentDirectoryPath(L"\\\\?\\F:\\c.exe"), L"\\\\?\\F:\\") << "ParentDirectoryPath preserves extended drive root backslash";
    EXPECT_EQ(ParentDirectoryPath(L"\\\\.\\G:\\d.exe"), L"\\\\.\\G:\\") << "ParentDirectoryPath preserves device drive root backslash";
    EXPECT_EQ(ParentDirectoryPath(L"D:\\Dir\\app.exe"), L"D:\\Dir") << "ParentDirectoryPath strips file name from directory path";
    EXPECT_TRUE(ParentDirectoryPath(L"relative.exe").empty()) << "ParentDirectoryPath returns empty for relative filename without slash";
}

} // namespace
