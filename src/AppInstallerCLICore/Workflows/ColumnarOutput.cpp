// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "ColumnarOutput.h"
#include "ExecutionContext.h"

#include <json/json.h>

namespace AppInstaller::CLI::Workflow
{
    std::optional<OutputFormat> ConvertToOutputFormat(std::string_view value)
    {
        std::string folded = Utility::FoldCase(value);
        if (folded == "json")
        {
            return OutputFormat::Json;
        }
        else if (folded == "csv")
        {
            return OutputFormat::Csv;
        }

        return std::nullopt;
    }

    std::string EscapeCsvField(std::string_view field)
    {
        bool needsQuoting = field.find_first_of(",\"\r\n") != std::string_view::npos;
        if (!needsQuoting)
        {
            return std::string{ field };
        }

        std::string result = "\"";
        for (char c : field)
        {
            if (c == '"')
            {
                result += "\"\"";
            }
            else
            {
                result += c;
            }
        }
        result += '"';
        return result;
    }

    namespace
    {
        void OutputJson(Execution::Context& context, const ColumnarData& data)
        {
            Json::Value root(Json::arrayValue);
            for (const auto& row : data.Rows)
            {
                Json::Value obj(Json::objectValue);
                for (size_t i = 0; i < data.Fields.size(); ++i)
                {
                    obj[data.Fields[i].Key] = row[i];
                }
                root.append(std::move(obj));
            }

            Json::StreamWriterBuilder writerBuilder;
            context.Reporter.Info() << Json::writeString(writerBuilder, root) << std::endl;
        }

        void OutputCsv(Execution::Context& context, const ColumnarData& data)
        {
            auto info = context.Reporter.Info();

            for (size_t i = 0; i < data.Fields.size(); ++i)
            {
                if (i != 0)
                {
                    info << ',';
                }
                info << EscapeCsvField(data.Fields[i].Key);
            }
            info << std::endl;

            for (const auto& row : data.Rows)
            {
                for (size_t i = 0; i < row.size(); ++i)
                {
                    if (i != 0)
                    {
                        info << ',';
                    }
                    info << EscapeCsvField(row[i]);
                }
                info << std::endl;
            }
        }
    }

    void OutputColumnarData(Execution::Context& context, const ColumnarData& data, OutputFormat format)
    {
        switch (format)
        {
        case OutputFormat::Json:
            OutputJson(context, data);
            break;
        case OutputFormat::Csv:
            OutputCsv(context, data);
            break;
        default:
            THROW_HR(E_UNEXPECTED);
        }
    }
}
