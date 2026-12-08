#ifndef APEX3_CLI_COMMON_H
#define APEX3_CLI_COMMON_H

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "common/Platform.h"

#include "apex3/apex3.h"
#include "ast/Ast.h"
#include "common/ApiNames.h"
#include "common/Diagnostics.h"
#include "common/Embedded.h"
#include "common/Fs.h"
#include "common/Source.h"
#include "common/TlsOptions.h"
#include "config/Config.h"
#include "common/Db.h"
#include "interp/ImportResolver.h"
#include "interp/Renderer.h"
#include "lexer/Lexer.h"
#include "PackageManager.h"
#include "SelfExtract.h"
#include "parser/TemplateParser.h"
#include "server/HttpServer.h"
#include "server/Security.h"
#include "template/TemplateScanner.h"

namespace apex3cli {

extern std::string gSelf;

bool readFile(const std::string& path, std::string& out, std::string& error);
std::string stripStringsAndComments(const std::string& source);
bool isIdentifierChar(char c);
bool containsIdentifier(const std::string& code, const std::string& name);
void printUsage(std::ostream& out);
std::string firstLineOf(const std::string& text);
void printTopics(std::ostream& out);
void writeFile(const std::string& path, const std::string& content);
std::string formatCode(const std::string& code, const std::string& fileName);
void collectTestFiles(const std::string& dir, std::vector<std::string>& out);
bool findProjectConfig(std::string& path);
bool loadConfig(const std::string& explicitPath, bool explicitGiven,
                apex3::Config& config, std::string& foundPath, std::string& error);
apex3::PackageManager makeManager(const apex3::Config& config, bool global,
                                  const std::string& foundPath, bool frozen = false);

// commands
int cmdVersion();
int cmdHelp(const std::string& topic);
int cmdExamples(const std::string& name);
int cmdHelpApi();
int cmdLint(const apex3::Config& config, const std::string& file);
int cmdParse(const apex3::Config& config, const std::string& file);
int cmdTokens(const apex3::Config& config, const std::string& file);
int cmdRun(const apex3::Config& config, const std::string& file);
int cmdFmt(const std::string& fileArg, bool writeInPlace);
int cmdTest(const apex3::Config& config, const std::string& pathArg);
int cmdInit(const std::string& dirArg, const std::string& tmpl, const std::string& name);
int cmdServe(const apex3::Config& config, const std::string& portArg,
             const std::string& tlsCert, const std::string& tlsKey);
int cmdSelfInstall(const std::vector<std::string>& args);
int cmdAudit(const apex3::Config& config, const std::string& configFile, bool json = false);
int cmdRepl(const apex3::Config& config);
int cmdDb(const apex3::Config& config, const std::string& sub, const std::string& name);

int cmdInstall(const apex3::Config& config, bool global, const std::string& foundPath,
               const std::string& spec, bool frozen);
int cmdRemove(const apex3::Config& config, bool global, const std::string& foundPath,
              const std::string& name, bool frozen);
int cmdUpdate(const apex3::Config& config, bool global, const std::string& foundPath,
              const std::string& name, bool frozen);
int cmdList(const apex3::Config& config, bool global, const std::string& foundPath);
int cmdSearch(const apex3::Config& config, bool global, const std::string& foundPath,
              const std::string& term);
int cmdInfo(const apex3::Config& config, bool global, const std::string& foundPath,
            const std::string& name);
int cmdPack(const apex3::Config& config, bool global, const std::string& foundPath,
            const std::string& outFile);

} // namespace apex3cli

#endif
