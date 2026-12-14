#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/inapppurchase.h>
#include <huxerui/inapppurchase_provider.h>

namespace huxerui::inapppurchase::detail {

StoreError MakeError(
    StoreErrorCode code,
    std::string message,
    std::string provider_id = {},
    std::optional<std::int64_t> provider_code = std::nullopt,
    bool is_retryable = false);

/// Creates a provider that succeeds on QueryCapabilities with UnsupportedPlatform and fails all operations with
/// StoreErrorCode::Unsupported.
std::shared_ptr<StoreProvider> CreateUnsupportedProvider(
    StoreAvailability availability = StoreAvailability::UnsupportedPlatform,
    StoreErrorCode error_code = StoreErrorCode::Unsupported,
    std::string provider_id = std::string(kProviderUnsupported),
    std::string display_name = "Unsupported",
    std::string reason = "In-app purchases are unsupported on this platform");

/// Platform hook implemented by each platform backend translation unit to register native PlatformModule factories.
void RegisterPlatformHooks(ApplicationContext& context, const InstallOptions& options);

/// Platform hook implemented by each platform backend translation unit to supply built-in provider registrations.
std::vector<ProviderRegistration> BuiltinProviderRegistrations(const InstallOptions& options);

/// Resolves FinishMode::Auto into FinishMode::Consume or FinishMode::Acknowledge based on ProductKind.
FinishMode ResolveFinishMode(ProductKind kind, FinishMode requested) noexcept;

} // namespace huxerui::inapppurchase::detail
