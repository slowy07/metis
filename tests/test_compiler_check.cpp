#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

#include "metis/application/checks/compiler_check.hpp"
#include "metis/domain/config.hpp"
#include "metis/domain/ports/shell_executor.hpp"

namespace {

using namespace metis;

struct MockShell : domain::ports::IShellExecutor {
  std::set<std::string> available{"g++", "ccache", "sccache"};
  std::vector<std::string> commands;

  std::string exec(const std::string&) override { return {}; }
  domain::ports::CapturedResult exec_captured(const std::string& cmd) override {
    commands.push_back(cmd);
    return {0, ""};
  }
  bool command_exists(const std::string& cmd) override { return available.contains(cmd); }
};

domain::config::Check MakeCompilerCheck() {
  domain::config::Check config;
  config.name = "compile";
  config.command = "g++";
  config.args = {"-std=c++20"};
  config.patterns = {"*.cpp"};
  return config;
}

}  // namespace

TEST(CompilerCheckTest, RoutesCompilationThroughCcacheWhenAvailable) {
  application::checks::CompilerCheck check(MakeCompilerCheck());
  MockShell shell;

  auto result = check.execute({"a.cpp"}, &shell, false, false);

  EXPECT_EQ(result.exit_code, 0);
  ASSERT_EQ(shell.commands.size(), 1u);
  EXPECT_NE(shell.commands.at(0).find("ccache 'g++' '-std=c++20' '-fsyntax-only' 'a.cpp'"),
            std::string::npos);
}

TEST(CompilerCheckTest, UsesSccacheWhenCcacheIsMissing) {
  application::checks::CompilerCheck check(MakeCompilerCheck());
  MockShell shell;
  shell.available = {"g++", "sccache"};

  auto result = check.execute({"a.cpp"}, &shell, false, false);

  EXPECT_EQ(result.exit_code, 0);
  ASSERT_EQ(shell.commands.size(), 1u);
  EXPECT_NE(shell.commands.at(0).find("sccache 'g++'"), std::string::npos);
}

TEST(CompilerCheckTest, RunsCompilerDirectlyWithoutCache) {
  application::checks::CompilerCheck check(MakeCompilerCheck());
  MockShell shell;
  shell.available = {"g++"};

  auto result = check.execute({"a.cpp"}, &shell, false, false);

  EXPECT_EQ(result.exit_code, 0);
  ASSERT_EQ(shell.commands.size(), 1u);
  EXPECT_EQ(shell.commands.at(0).find("ccache"), std::string::npos);
  EXPECT_EQ(shell.commands.at(0).find("sccache"), std::string::npos);
  EXPECT_TRUE(shell.commands.at(0).starts_with("'g++'"));
}
