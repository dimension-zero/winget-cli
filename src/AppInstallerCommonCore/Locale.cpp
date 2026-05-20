// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "winget/Locale.h"
#include "AppInstallerStrings.h"
#include "AppInstallerLogging.h"
#include <mutex>

namespace AppInstaller::Locale
{
    namespace
    {
        constexpr int MAX_LOCALE_SNAME_LEN = 85;

        typedef bool(WINAPI* IsWellFormedTagFunc)(PCWSTR);
        typedef HRESULT(WINAPI* GetDistanceOfClosestLanguageInListFunc)(PCWSTR, PCWSTR, wchar_t, double*);

        static IsWellFormedTagFunc s_isWellFormed = nullptr;
        static GetDistanceOfClosestLanguageInListFunc s_getDistance = nullptr;
        static std::once_flag s_bcp47InitFlag;

        void EnsureBcp47Functions()
        {
            std::call_once(s_bcp47InitFlag, []()
            {
                // Try the primary DLL first; fall back to the downlevel one.
                // We will just leak the module handle — it is shared by both functions.
                HMODULE module = LoadLibraryExW(L"bcp47mrm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (module == nullptr)
                {
                    // In downlevel OS, the API is exposed by bcp47langs.dll.
                    module = LoadLibraryExW(L"bcp47langs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                }

                if (module != nullptr)
                {
                    s_isWellFormed = reinterpret_cast<IsWellFormedTagFunc>(GetProcAddress(module, "IsWellFormedTag"));
                    s_getDistance  = reinterpret_cast<GetDistanceOfClosestLanguageInListFunc>(GetProcAddress(module, "GetDistanceOfClosestLanguageInList"));

                    // If neither function was found the module is not useful; release it.
                    if (s_isWellFormed == nullptr && s_getDistance == nullptr)
                    {
                        FreeLibrary(module);
                    }
                }
            });
        }
    }

    bool IsWellFormedBcp47Tag(std::string_view bcp47Tag)
    {
        // Before new SDK is released, we need to use LoadLibrary/GetProcAddress
        EnsureBcp47Functions();

        if (s_isWellFormed == nullptr)
        {
            // Didn't find an implementation. Just return true.
            AICLI_LOG(Core, Warning, << "bcp47 module not found.");
            return true;
        }

        auto wBcp47Tag = Utility::ConvertToUTF16(bcp47Tag);
        return s_isWellFormed(wBcp47Tag.c_str());
    }

    double GetDistanceOfLanguage(std::string_view target, std::string_view available)
    {
        // Before new SDK is released, we need to use LoadLibrary/GetProcAddress
        EnsureBcp47Functions();

        if (s_getDistance == nullptr)
        {
            // Didn't find an implementation. Just return 0 as no match.
            AICLI_LOG(Core, Warning, << "bcp47 module not found.");
            return 0;
        }

        double distance = 0;
        auto wTarget = Utility::ConvertToUTF16(target);
        auto wAvailable = Utility::ConvertToUTF16(available);

        // Do not check HRESULT because the method returns ERROR_NO_MATCH on no match, which is a valid case.
        (void)s_getDistance(wTarget.c_str(), wAvailable.c_str(), L';' /* Not used, we compare one at a time */, &distance);
        return distance;
    }

    std::vector<std::string> GetUserPreferredLanguages()
    {
        std::vector<std::string> result;

        for (const auto& lang : winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages())
        {
            result.emplace_back(Utility::ConvertToUTF8(lang));
        }

        return result;
    }

    std::vector<std::wstring> GetUserPreferredLanguagesUTF16()
    {
        std::vector<std::wstring> result;

        for (const auto& lang : winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages())
        {
            result.emplace_back(std::wstring(lang));
        }

        return result;
    }

    std::string LocaleIdToBcp47Tag(LCID localeId)
    {
        WCHAR localeName[MAX_LOCALE_SNAME_LEN] = {0};
        int ret = LCIDToLocaleName(
            localeId,
            localeName,
            MAX_LOCALE_SNAME_LEN,
            LOCALE_ALLOW_NEUTRAL_NAMES);

        if (ret <= 0)
        {
            return {};
        }

        return Utility::ConvertToUTF8(std::wstring(localeName));
    }
}
