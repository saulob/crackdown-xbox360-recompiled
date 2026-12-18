#pragma once

#include <memory>
#include <utility>

#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/title_runtime.h>

namespace crackdown::test {

// The module must outlive the runtime, so a test declares it before the runtime.
inline bool UseImage(rex::kernel::TitleRuntime& runtime, rex::kernel::RecompiledModule& code) {
  return static_cast<bool>(runtime.SetImageSelector(
      [&code](const rex::kernel::ImageQuery&) -> rex::Result<rex::kernel::IRecompiledImage*> {
        return static_cast<rex::kernel::IRecompiledImage*>(&code);
      }));
}

inline std::unique_ptr<rex::kernel::TitleRuntime> MakeTitleRuntime(rex::kernel::RecompiledModule& code) {
  auto runtime = std::make_unique<rex::kernel::TitleRuntime>();
  if (!UseImage(*runtime, code)) {
    return nullptr;
  }
  return runtime;
}

}  // namespace crackdown::test
