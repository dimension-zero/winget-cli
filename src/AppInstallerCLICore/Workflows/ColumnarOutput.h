// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace AppInstaller::CLI::Execution { struct Context; }

namespace AppInstaller::CLI::Workflow
{
    // Output format for search/list results. Table is the default, rendered via Execution::TableOutput
    // and not handled by this header. Json/Csv are rendered by OutputColumnarData below.
    enum class OutputFormat
    {
        Table,
        Json,
        Csv,
    };

    // One column of columnar (json/csv) output. Key is a stable, English, PascalCase
    // identifier used as both the JSON object key and the CSV header row — not localized,
    // so scripted consumers get a consistent shape regardless of system language.
    struct ColumnarField
    {
        std::string Key;
    };

    struct ColumnarData
    {
        std::vector<ColumnarField> Fields;
        std::vector<std::vector<std::string>> Rows; // Rows[r][c] aligned to Fields
    };

    // Parses "json"/"csv" case-insensitively. Returns nullopt for anything else.
    std::optional<OutputFormat> ConvertToOutputFormat(std::string_view value);

    // Escapes one CSV field per RFC4180: quotes the field if it contains a comma, quote,
    // or newline, doubling any internal quotes.
    std::string EscapeCsvField(std::string_view field);

    // Writes `data` as JSON (array of objects keyed by Fields[i].Key) or CSV (header row of
    // keys + escaped rows) to context.Reporter.Info(). Does not handle OutputFormat::Table.
    void OutputColumnarData(Execution::Context& context, const ColumnarData& data, OutputFormat format);
}
