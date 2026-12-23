#define DUCKDB_EXTENSION_MAIN

// Standard library
#include <string>
#include <vector>

// DuckDB
#include "duckdb/parser/expression/constant_expression.hpp"
#include "duckdb/parser/expression/function_expression.hpp"
#include "duckdb/parser/statement/copy_statement.hpp"
#include "duckdb/parser/tableref/table_function_ref.hpp"
#include "duckdb/planner/binder.hpp"

// GSheets extension
#include "gsheets_extension.hpp"
#include "gsheets_auth.hpp"
#include "gsheets_copy.hpp"
#include "gsheets_read.hpp"

// Utils
#include "utils/version.hpp"

// OpenSSL linked through vcpkg
#include <openssl/opensslv.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/bio.h>

namespace duckdb {

unique_ptr<TableRef> ReadSheetReplacement(ClientContext &context, ReplacementScanInput &input,
                                          optional_ptr<ReplacementScanData> data) {
	auto table_name = ReplacementScan::GetFullPath(input);
	if (!StringUtil::StartsWith(table_name, "https://docs.google.com/spreadsheets/d/")) {
		return nullptr;
	}
	auto table_function = make_uniq<TableFunctionRef>();
	vector<unique_ptr<ParsedExpression>> children;
	children.push_back(ConstantExpression::String(table_name));
	table_function->function = make_uniq<FunctionExpression>("read_gsheet", std::move(children));

	if (!FileSystem::HasGlob(table_name)) {
		auto &fs = FileSystem::GetFileSystem(context);
		table_function->alias = Identifier(fs.ExtractBaseName(table_name));
	}

	return std::move(table_function);
}

// DuckDB 2.0.0 fails to COPY TO any URL that httpfs handles (fixed in 2.0.1), so strip the scheme before binding
static BoundStatement PlanGSheetCopy(Binder &binder, CopyStatement &stmt) {
	auto &path = stmt.info->file_path;
	path = StringUtil::Replace(StringUtil::Replace(path, "https://", ""), "http://", "");
	stmt.info->format = "gsheet_write";
	return binder.Bind(stmt);
}

static void LoadInternal(ExtensionLoader &loader) {
	// Initialize OpenSSL
	SSL_library_init();
	SSL_load_error_strings();
	OpenSSL_add_all_algorithms();

	// Register read_gsheet table function
	TableFunction read_gsheet_function("read_gsheet", {LogicalType::VARCHAR}, ReadSheetFunction, ReadSheetBind);
	read_gsheet_function.GetSignature().WithTypedKwargs("options", [](TypedKwargs &options) {
		options.Add("header", LogicalType::BOOLEAN);
		options.Add("sheet", LogicalType::VARCHAR);
		options.Add("range", LogicalType::VARCHAR);
		options.Add("all_varchar", LogicalType::BOOLEAN);
	});

	GSheetCopyFunction gsheet_copy_function;
	CopyFunction gsheet_plan_function("gsheet");
	gsheet_plan_function.plan = PlanGSheetCopy;

	loader.RegisterFunction(read_gsheet_function);
	loader.RegisterFunction(gsheet_copy_function);
	loader.RegisterFunction(gsheet_plan_function);
	CreateGsheetSecretFunctions::Register(loader);
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());

	config.replacement_scans.emplace_back(ReadSheetReplacement);
}

void GsheetsExtension::Load(ExtensionLoader &loader) {
	LoadInternal(loader);
}

std::string GsheetsExtension::Name() {
	return "gsheets";
}

std::string GsheetsExtension::Version() const {
	return duckdb::getVersion();
}

} // namespace duckdb

extern "C" {

DUCKDB_CPP_EXTENSION_ENTRY(gsheets, loader) {
	duckdb::LoadInternal(loader);
}
}

#ifndef DUCKDB_EXTENSION_MAIN
#error DUCKDB_EXTENSION_MAIN not defined
#endif
