#include "../../../src/inapppurchase_internal.h"

namespace huxerui::inapppurchase::detail {

void RegisterPlatformHooks(ApplicationContext&, const InstallOptions&) {}

std::vector<ProviderRegistration> BuiltinProviderRegistrations(const InstallOptions&) {
  return {
      ProviderRegistration{
          .provider_id = std::string(kProviderUnsupported),
          .priority = -100,
          .factory = [](Runtime&) -> std::shared_ptr<StoreProvider> {
            return CreateUnsupportedProvider(
                StoreAvailability::UnsupportedPlatform,
                StoreErrorCode::Unsupported,
                std::string(kProviderUnsupported),
                "Unsupported (Windows)",
                "HuxerUI InAppPurchase has no built-in store provider on Windows; register a custom StoreProvider if needed");
          },
      },
  };
}

} // namespace huxerui::inapppurchase::detail
