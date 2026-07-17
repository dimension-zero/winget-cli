// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "SearchCommand.h"
#include "Workflows/CompletionFlow.h"
#include "Workflows/WorkflowBase.h"
#include "Resources.h"

namespace AppInstaller::CLI
{
    using namespace AppInstaller::CLI::Execution;
    using namespace AppInstaller::CLI::Workflow;
    using namespace AppInstaller::Utility::literals;
    using namespace std::string_view_literals;

    std::vector<Argument> SearchCommand::GetArguments() const
    {
        // Compile-time count of sort field values, used to cap --sort argument count.
        static constexpr size_t s_sortFieldCount = AppInstaller::GetExponentialEnumValuesCount(Settings::SortField::None);

        return {
            Argument::ForType(Execution::Args::Type::Query),
            Argument::ForType(Execution::Args::Type::Id),
            Argument::ForType(Execution::Args::Type::Name),
            Argument::ForType(Execution::Args::Type::Moniker),
            Argument::ForType(Execution::Args::Type::Tag),
            Argument::ForType(Execution::Args::Type::Command),
            Argument::ForType(Execution::Args::Type::Source),
            Argument::ForType(Execution::Args::Type::Count),
            Argument::ForType(Execution::Args::Type::Exact),
            Argument::ForType(Execution::Args::Type::CustomHeader),
            Argument::ForType(Execution::Args::Type::AuthenticationMode),
            Argument::ForType(Execution::Args::Type::AuthenticationAccount),
            Argument::ForType(Execution::Args::Type::AcceptSourceAgreements),
            Argument::ForType(Execution::Args::Type::ListVersions),
            Argument::ForType(Execution::Args::Type::SearchExtended),
            Argument{ Execution::Args::Type::Sort, Resource::String::SortArgumentDescription, ArgumentType::Standard }.SetCountLimit(s_sortFieldCount),
            Argument{ Execution::Args::Type::SortAscending, Resource::String::SortAscendingArgumentDescription, ArgumentType::Flag },
            Argument{ Execution::Args::Type::SortDescending, Resource::String::SortDescendingArgumentDescription, ArgumentType::Flag },
            Argument{ Execution::Args::Type::OutputFormat, Resource::String::OutputFormatArgumentDescription, ArgumentType::Standard },
        };
    }

    Resource::LocString SearchCommand::ShortDescription() const
    {
        return { Resource::String::SearchCommandShortDescription };
    }

    Resource::LocString SearchCommand::LongDescription() const
    {
        return { Resource::String::SearchCommandLongDescription };
    }

    void SearchCommand::Complete(Execution::Context& context, Execution::Args::Type valueType) const
    {
        switch (valueType)
        {
        case Execution::Args::Type::Query:
            context <<
                Workflow::OpenSource() <<
                Workflow::RequireCompletionWordNonEmpty <<
                Workflow::SearchSourceForManyCompletion <<
                Workflow::CompleteWithMatchedField;
            break;
        case Execution::Args::Type::Id:
        case Execution::Args::Type::Name:
        case Execution::Args::Type::Moniker:
        case Execution::Args::Type::Tag:
        case Execution::Args::Type::Command:
        case Execution::Args::Type::Source:
            context <<
                Workflow::CompleteWithSingleSemanticsForValue(valueType);
            break;
        }
    }

    Utility::LocIndView SearchCommand::HelpLink() const
    {
        return "https://aka.ms/winget-command-search"_liv;
    }

    void SearchCommand::ValidateArgumentsInternal(Args& execArgs) const
    {
        Argument::ValidateCommonArguments(execArgs);

        if (execArgs.Contains(Execution::Args::Type::Sort))
        {
            for (const auto& arg : *execArgs.GetArgs(Execution::Args::Type::Sort))
            {
                if (Settings::ConvertToSortField(arg) == Settings::SortField::Available)
                {
                    throw CommandException(Resource::String::InvalidArgumentValueError(
                        ArgumentCommon::ForType(Execution::Args::Type::Sort).Name,
                        Utility::Join(", "_liv, std::vector<Utility::LocIndString>{ "name"_lis, "id"_lis, "version"_lis, "source"_lis, "relevance"_lis })));
                }
            }
        }
    }

    void SearchCommand::ExecuteInternal(Context& context) const
    {
        context.SetFlags(Execution::ContextFlag::TreatSourceFailuresAsWarning);

        context <<
            Workflow::OpenSource() <<
            Workflow::SearchSourceForMany <<
            Workflow::HandleSearchResultFailures;

            if (context.Args.Contains(Execution::Args::Type::ListVersions))
            {
                context <<
                Workflow::EnsureOneMatchFromSearchResult(OperationType::Search) <<
                Workflow::ReportPackageIdentity <<
                Workflow::ShowAppVersions;
            }
            else
            {
                context << 
                    Workflow::EnsureMatchesFromSearchResult(OperationType::Search) <<
                    Workflow::ReportSearchResult;
            }
        
    }
}
