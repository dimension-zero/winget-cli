// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
//
// Tests for the shared json/csv columnar renderer used by `search --format` and `list --format`.
// Command-level validation of the --format argument value lives in Command.cpp tests.
#include "pch.h"
#include "TestCommon.h"
#include "ExecutionContext.h"
#include "Workflows/ColumnarOutput.h"

#include <json/json.h>

using namespace AppInstaller::CLI::Workflow;
using namespace AppInstaller::CLI::Execution;
using namespace TestCommon;

namespace
{
    ColumnarData MakeTwoByTwoData()
    {
        ColumnarData data;
        data.Fields = { { "Name" }, { "Id" } };
        data.Rows = {
            { "Notepad++", "Notepad++.Notepad++" },
            { "Value, with comma", "Quote\"Id" },
        };
        return data;
    }

    // Reporter output may carry decoration around the payload; parse from the first '['.
    Json::Value ParseJsonOutput(const std::string& output)
    {
        size_t start = output.find('[');
        REQUIRE(start != std::string::npos);

        Json::Value root;
        std::istringstream stream{ output.substr(start) };
        stream >> root;
        return root;
    }
}

TEST_CASE("ColumnarOutput_ConvertToOutputFormat", "[columnaroutput]")
{
    REQUIRE(ConvertToOutputFormat("json") == OutputFormat::Json);
    REQUIRE(ConvertToOutputFormat("csv") == OutputFormat::Csv);

    // Case-insensitive
    REQUIRE(ConvertToOutputFormat("JSON") == OutputFormat::Json);
    REQUIRE(ConvertToOutputFormat("Csv") == OutputFormat::Csv);

    // Invalid values parse to nothing; Command::ValidateArguments turns this into a user error.
    REQUIRE_FALSE(ConvertToOutputFormat("").has_value());
    REQUIRE_FALSE(ConvertToOutputFormat("table").has_value());
    REQUIRE_FALSE(ConvertToOutputFormat("xml").has_value());
    REQUIRE_FALSE(ConvertToOutputFormat("json ").has_value());
}

TEST_CASE("ColumnarOutput_EscapeCsvField", "[columnaroutput]")
{
    // Plain fields pass through unquoted
    REQUIRE(EscapeCsvField("plain") == "plain");
    REQUIRE(EscapeCsvField("") == "");
    REQUIRE(EscapeCsvField("with space") == "with space");

    // RFC4180: comma, quote, CR, or LF force quoting; internal quotes are doubled
    REQUIRE(EscapeCsvField("a,b") == "\"a,b\"");
    REQUIRE(EscapeCsvField("say \"hi\"") == "\"say \"\"hi\"\"\"");
    REQUIRE(EscapeCsvField("line1\nline2") == "\"line1\nline2\"");
    REQUIRE(EscapeCsvField("line1\r\nline2") == "\"line1\r\nline2\"");
    REQUIRE(EscapeCsvField("\"") == "\"\"\"\"");
}

TEST_CASE("ColumnarOutput_Json_ArrayOfObjectsWithStableKeys", "[columnaroutput]")
{
    std::ostringstream output;
    Context context{ output, std::cin };

    OutputColumnarData(context, MakeTwoByTwoData(), OutputFormat::Json);

    Json::Value root = ParseJsonOutput(output.str());
    REQUIRE(root.isArray());
    REQUIRE(root.size() == 2);

    // PascalCase keys, values aligned to fields — the contract scripted consumers depend on
    REQUIRE(root[0]["Name"].asString() == "Notepad++");
    REQUIRE(root[0]["Id"].asString() == "Notepad++.Notepad++");
    REQUIRE(root[1]["Name"].asString() == "Value, with comma");
    REQUIRE(root[1]["Id"].asString() == "Quote\"Id");
}

TEST_CASE("ColumnarOutput_Json_EmptyRowsEmitsEmptyArray", "[columnaroutput]")
{
    std::ostringstream output;
    Context context{ output, std::cin };

    ColumnarData data;
    data.Fields = { { "Name" }, { "Id" } };

    OutputColumnarData(context, data, OutputFormat::Json);

    Json::Value root = ParseJsonOutput(output.str());
    REQUIRE(root.isArray());
    REQUIRE(root.empty());
}

TEST_CASE("ColumnarOutput_Csv_HeaderAndEscapedRows", "[columnaroutput]")
{
    std::ostringstream output;
    Context context{ output, std::cin };

    OutputColumnarData(context, MakeTwoByTwoData(), OutputFormat::Csv);

    std::string result = output.str();

    // Header row is the stable English keys, unlocalized
    REQUIRE(result.find("Name,Id") != std::string::npos);

    // Plain row unquoted
    REQUIRE(result.find("Notepad++,Notepad++.Notepad++") != std::string::npos);

    // Comma-containing and quote-containing fields escaped per RFC4180
    REQUIRE(result.find("\"Value, with comma\",\"Quote\"\"Id\"") != std::string::npos);
}

TEST_CASE("ColumnarOutput_Csv_EmptyRowsEmitsHeaderOnly", "[columnaroutput]")
{
    std::ostringstream output;
    Context context{ output, std::cin };

    ColumnarData data;
    data.Fields = { { "Name" }, { "Id" } };

    OutputColumnarData(context, data, OutputFormat::Csv);

    std::string result = output.str();
    REQUIRE(result.find("Name,Id") != std::string::npos);
    REQUIRE(result.find("Notepad") == std::string::npos);
}
