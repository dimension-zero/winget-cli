// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "AppInstallerStrings.h"
#include "winget/Rest.h"
#include <winget/JsonUtil.h>
#include <unordered_set>

namespace AppInstaller::Rest
{
    utility::string_t GetRestAPIBaseUri(std::string uri)
    {
        // Trim
        if (!uri.empty())
        {
            uri = AppInstaller::Utility::Trim(uri);

            // Remove trailing forward slash
            if (uri.back() == '/')
            {
                uri.pop_back();
            }
        }

        // Encode the Uri
        return web::uri::encode_uri(JSON::GetUtilityString(uri));
    }

    bool IsValidUri(const utility::string_t& restApiUri)
    {
        return web::uri::validate(restApiUri);
    }

    utility::string_t AppendPathToUri(const utility::string_t& restApiUri, const utility::string_t& path)
    {
        web::uri_builder builder(restApiUri);
        builder.append_path(path, true);
        return builder.to_string();
    }

    utility::string_t AppendQueryParamsToUri(const utility::string_t& uri, const std::map<std::string_view, std::string>& queryParameters)
    {
        web::http::uri_builder builder{ uri };

        for (auto& pair : queryParameters)
        {
            builder.append_query(
                utility::conversions::to_string_t(std::string{ pair.first }),
                utility::conversions::to_string_t(pair.second),
                true);
        }

        return builder.to_string();
    }

    std::vector<std::string> GetUniqueItems(const std::vector<std::string>& list)
    {
        std::unordered_set<std::string> seen;
        seen.reserve(list.size());
        std::vector<std::string> result;
        result.reserve(list.size());
        for (const auto& item : list)
        {
            if (seen.insert(item).second)
            {
                result.push_back(item);
            }
        }
        return result;
    }
}
