#include <gtest/gtest.h>

#include <string>

#include "metis/domain/config.hpp"
#include "metis/domain/workflow.hpp"

namespace metis::domain::workflow {
namespace {

TEST(WorkflowGenerationTest, NoPinEmitsNoToolchainStep) {
  config::ProjectConfig cfg;
  WorkflowConfig wf;
  auto out = generate_github_actions(cfg, wf);

  EXPECT_EQ(out.find("Install pinned toolchain"), std::string::npos);
  EXPECT_EQ(out.find("toolchain install"), std::string::npos);
  EXPECT_NE(out.find("run: chmod +x ./metis\n\n      - name: Run metis"), std::string::npos);
}

TEST(WorkflowGenerationTest, GccPinEmitsInstallStepAfterChmod) {
  config::ProjectConfig cfg;
  WorkflowConfig wf;
  wf.toolchain = "gcc-13.2.0";
  auto out = generate_github_actions(cfg, wf);

  auto chmod = out.find("chmod +x");
  auto install = out.find("run: ./metis toolchain install gcc@13");
  auto run = out.find("- name: Run metis");
  ASSERT_NE(chmod, std::string::npos);
  ASSERT_NE(install, std::string::npos);
  ASSERT_NE(run, std::string::npos);
  EXPECT_LT(chmod, install);
  EXPECT_LT(install, run);
}

TEST(WorkflowGenerationTest, PlainFamilyPinEmitsUnversionedInstall) {
  WorkflowConfig wf;
  wf.toolchain = "gcc";
  auto out = generate_github_actions({}, wf);

  EXPECT_NE(out.find("run: ./metis toolchain install gcc\n"), std::string::npos);
}

TEST(WorkflowGenerationTest, NonInstallablePinEmitsCommentOnly) {
  WorkflowConfig wf;
  wf.toolchain = "appleclang-15";
  auto out = generate_github_actions({}, wf);

  EXPECT_EQ(out.find("toolchain install"), std::string::npos);
  EXPECT_NE(out.find("# toolchain pin 'appleclang-15'"), std::string::npos);
}

TEST(WorkflowGenerationTest, GitLabPinRunsAfterChmod) {
  WorkflowConfig wf;
  wf.platform = Platform::GitLabCI;
  wf.toolchain = "gcc-13.2.0";
  auto out = generate_workflow({}, wf);

  auto chmod = out.find("chmod +x");
  auto install = out.find("- ./metis toolchain install gcc@13");
  auto run = out.find("./metis run --all-files");
  ASSERT_NE(chmod, std::string::npos);
  ASSERT_NE(install, std::string::npos);
  ASSERT_NE(run, std::string::npos);
  EXPECT_LT(chmod, install);
  EXPECT_LT(install, run);
}

TEST(WorkflowGenerationTest, GitLabNoPinEmitsNoStep) {
  WorkflowConfig wf;
  wf.platform = Platform::GitLabCI;
  auto out = generate_workflow({}, wf);

  EXPECT_EQ(out.find("toolchain install"), std::string::npos);
  EXPECT_NE(out.find("chmod +x ./metis\n    - ./metis run --all-files"), std::string::npos);
}

}  // namespace
}  // namespace metis::domain::workflow
