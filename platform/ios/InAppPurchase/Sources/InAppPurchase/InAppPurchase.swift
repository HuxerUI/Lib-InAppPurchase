import Foundation
import StoreKit
import UIKit

@_cdecl("HUXInAppPurchaseInvoke")
public func huxInAppPurchaseInvoke(
    _ rawRequest: UnsafeRawPointer,
    _ completion: @escaping @convention(block) (NSDictionary) -> Void
) {
    let request = Unmanaged<NSDictionary>.fromOpaque(rawRequest).takeUnretainedValue()
    let copied = request.copy() as? NSDictionary ?? NSDictionary()
    Task {
        let response = await IOSStoreKit2Bridge.shared.handle(copied)
        completion(response)
    }
}

@_cdecl("HUXInAppPurchaseStartObserver")
public func huxInAppPurchaseStartObserver(
    _ onEvent: @escaping @convention(block) (NSDictionary) -> Void
) -> UInt64 {
    IOSStoreKit2Bridge.shared.startObserver(onEvent)
}

@_cdecl("HUXInAppPurchaseStopObserver")
public func huxInAppPurchaseStopObserver(_ handle: UInt64) {
    IOSStoreKit2Bridge.shared.stopObserver(handle)
}

private final class IOSStoreKit2Bridge: @unchecked Sendable {
    static let shared = IOSStoreKit2Bridge()

    private let lock = NSLock()
    private var nextObserverId: UInt64 = 1
    private var observerTasks: [UInt64: Task<Void, Never>] = [:]
    private var cachedProducts: [String: Product] = [:]

    func startObserver(_ onEvent: @escaping @convention(block) (NSDictionary) -> Void) -> UInt64 {
        lock.lock()
        let id = nextObserverId
        nextObserverId += 1
        let task = Task.detached { [weak self] in
            guard let self else { return }
            for await verification in Transaction.unfinished {
                if Task.isCancelled { return }
                let payload = await self.encodeVerificationTransaction(verification, requiresFinish: true)
                onEvent(["ok": true, "transaction": payload] as NSDictionary)
            }
            for await verification in Transaction.updates {
                if Task.isCancelled { return }
                let isRevoked: Bool
                switch verification {
                case .verified(let tx):
                    isRevoked = tx.revocationDate != nil
                case .unverified(let tx, _):
                    isRevoked = tx.revocationDate != nil
                }
                let payload = await self.encodeVerificationTransaction(verification, requiresFinish: !isRevoked)
                onEvent(["ok": true, "transaction": payload] as NSDictionary)
            }
        }
        observerTasks[id] = task
        lock.unlock()
        return id
    }

    func stopObserver(_ handle: UInt64) {
        lock.lock()
        let task = observerTasks.removeValue(forKey: handle)
        lock.unlock()
        task?.cancel()
    }

    func handle(_ request: NSDictionary) async -> NSDictionary {
        guard let method = request["method"] as? String else {
            return makeError("invalid-argument", "StoreKit 2 request is missing method", retryable: false)
        }
        switch method {
        case "queryCapabilities":
            return handleQueryCapabilities()
        case "queryStorefront":
            return await handleQueryStorefront()
        case "queryProducts":
            return await handleQueryProducts(request)
        case "purchase":
            return await handlePurchase(request)
        case "queryUnfinishedTransactions":
            return await handleQueryUnfinished()
        case "finishTransaction":
            return await handleFinishTransaction(request)
        case "queryEntitlements":
            return await handleQueryEntitlements()
        case "restorePurchases":
            return await handleRestorePurchases()
        case "showManageSubscriptions":
            return await handleShowManageSubscriptions(request)
        case "presentOfferCodeRedemption":
            return await handlePresentOfferCodeRedemption(request)
        default:
            return makeError("unsupported", "Unknown StoreKit 2 method: \(method)", retryable: false)
        }
    }

    private func handleQueryCapabilities() -> NSDictionary {
        let canPay = AppStore.canMakePayments
        return [
            "ok": true,
            "availability": canPay ? "available" : "billing-unavailable",
            "providerId": "apple.storekit2",
            "providerDisplayName": "Apple App Store",
            "supportsConsumables": true,
            "supportsNonConsumables": true,
            "supportsAutoRenewableSubscriptions": true,
            "supportsNonRenewableSubscriptions": true,
            "supportsSubscriptionOffers": true,
            "supportsSubscriptionChange": false,
            "supportsRestorePurchases": true,
            "supportsPendingTransactions": true,
            "supportsQuantity": true,
            "supportsAccountToken": true,
            "supportsManageSubscriptionsUi": true,
            "supportsOfferCodeRedemptionUi": true,
            "supportsStorefrontQuery": true,
        ]
    }

    private func handleQueryStorefront() async -> NSDictionary {
        guard let storefront = await Storefront.current else {
            return makeError("billing-unavailable", "Apple App Store storefront is unavailable", retryable: true)
        }
        return [
            "ok": true,
            "countryCode": storefront.countryCode,
            "currencyCode": "",
        ]
    }

    private func handleQueryProducts(_ request: NSDictionary) async -> NSDictionary {
        guard let descriptors = request["products"] as? [[String: Any]] else {
            return makeError("invalid-argument", "StoreKit 2 queryProducts expects product descriptors", retryable: false)
        }
        var requestedIds: [String] = []
        requestedIds.reserveCapacity(descriptors.count)
        for item in descriptors {
            if let id = item["id"] as? String {
                requestedIds.append(id)
            }
        }
        do {
            let fetched = try await Product.products(for: requestedIds)
            var foundMap: [String: Product] = [:]
            for product in fetched {
                foundMap[product.id] = product
            }
            lock.lock()
            for (id, product) in foundMap {
                cachedProducts[id] = product
            }
            lock.unlock()

            var encodedProducts: [[String: Any]] = []
            var invalidIds: [String] = []
            for id in requestedIds {
                if let product = foundMap[id] {
                    encodedProducts.append(encodeProduct(product))
                } else {
                    invalidIds.append(id)
                }
            }
            return [
                "ok": true,
                "products": encodedProducts,
                "invalidProductIds": invalidIds,
            ]
        } catch {
            return mapStoreError(error)
        }
    }

    private func handlePurchase(_ request: NSDictionary) async -> NSDictionary {
        guard let productId = request["productId"] as? String else {
            return makeError("invalid-argument", "StoreKit 2 purchase is missing productId", retryable: false)
        }
        if !AppStore.canMakePayments {
            return makeError("billing-unavailable", "In-app purchases are restricted on this device", retryable: false)
        }

        let product: Product
        lock.lock()
        let cached = cachedProducts[productId]
        lock.unlock()
        if let cached {
            product = cached
        } else {
            do {
                let list = try await Product.products(for: [productId])
                guard let resolved = list.first else {
                    return makeError("product-not-found", "App Store product not found: \(productId)", retryable: false)
                }
                lock.lock()
                cachedProducts[productId] = resolved
                lock.unlock()
                product = resolved
            } catch {
                return mapStoreError(error)
            }
        }

        var options: Set<Product.PurchaseOption> = []
        if let quantity = request["quantity"] as? Int, quantity > 1 {
            options.insert(.quantity(quantity))
        }
        if let accountToken = request["accountToken"] as? String, !accountToken.isEmpty {
            guard let uuid = UUID(uuidString: accountToken) else {
                return makeError(
                    "invalid-argument",
                    "StoreKit 2 account_token must be a valid UUID string",
                    retryable: false)
            }
            options.insert(.appAccountToken(uuid))
        }
        if let promo = request["promotionalOffer"] as? [String: Any],
           let offerId = promo["offerId"] as? String,
           let keyId = promo["keyId"] as? String,
           let nonceStr = promo["nonce"] as? String,
           let sigBase64 = promo["signature"] as? String,
           let timestampMs = promo["timestampMs"] as? Int64 {
            guard let nonce = UUID(uuidString: nonceStr),
                  let signatureData = Data(base64Encoded: sigBase64) else {
                return makeError(
                    "invalid-argument",
                    "StoreKit 2 promotional offer nonce or Base64 signature is invalid",
                    retryable: false)
            }
            options.insert(.promotionalOffer(
                offerID: offerId,
                keyID: keyId,
                nonce: nonce,
                signature: signatureData,
                timestamp: Int(timestampMs)))
        }

        do {
            let purchaseResult: Product.PurchaseResult = try await executePurchase(
                product: product, options: options)
            switch purchaseResult {
            case .success(let verification):
                let encoded = await encodeVerificationTransaction(verification, requiresFinish: true)
                return [
                    "ok": true,
                    "status": "purchased",
                    "transaction": encoded,
                ]
            case .pending:
                let pendingTx: [String: Any] = [
                    "providerId": "apple.storekit2",
                    "transactionId": "",
                    "originalTransactionId": "",
                    "productId": product.id,
                    "productKind": encodeProductKind(product.type),
                    "quantity": (request["quantity"] as? Int) ?? 1,
                    "status": "pending",
                    "environment": "unknown",
                    "ownership": "purchased",
                    "requiresFinish": false,
                    "verification": [
                        "format": "apple-jws",
                        "token": "",
                        "signedData": "",
                        "signature": "",
                        "signatureAlgorithm": "ES256",
                        "localVerification": "not-checked",
                    ],
                ]
                return [
                    "ok": true,
                    "status": "pending",
                    "transaction": pendingTx,
                ]
            case .userCancelled:
                return makeError("user-canceled", "User canceled the App Store purchase", retryable: false)
            @unknown default:
                return makeError("platform-failure", "StoreKit 2 returned an unrecognized purchase result", retryable: false)
            }
        } catch {
            return mapStoreError(error)
        }
    }

    @MainActor
    private func executePurchase(
        product: Product,
        options: Set<Product.PurchaseOption>
    ) async throws -> Product.PurchaseResult {
        return try await product.purchase(options: options)
    }

    private func handleQueryUnfinished() async -> NSDictionary {
        var items: [[String: Any]] = []
        for await verification in Transaction.unfinished {
            items.append(await encodeVerificationTransaction(verification, requiresFinish: true))
        }
        return ["ok": true, "transactions": items]
    }

    private func handleFinishTransaction(_ request: NSDictionary) async -> NSDictionary {
        guard let txIdStr = request["transactionId"] as? String, let targetId = UInt64(txIdStr) else {
            return makeError("invalid-argument", "StoreKit 2 finishTransaction requires a numeric transactionId", retryable: false)
        }
        for await verification in Transaction.unfinished {
            switch verification {
            case .verified(let tx) where tx.id == targetId:
                await tx.finish()
                return ["ok": true]
            case .unverified(let tx, _) where tx.id == targetId:
                await tx.finish()
                return ["ok": true]
            default:
                continue
            }
        }
        return ["ok": true]
    }

    private func handleQueryEntitlements() async -> NSDictionary {
        var items: [[String: Any]] = []
        for await verification in Transaction.currentEntitlements {
            items.append(await encodeEntitlement(verification))
        }
        return ["ok": true, "entitlements": items]
    }

    private func handleRestorePurchases() async -> NSDictionary {
        do {
            try await AppStore.sync()
            return await handleQueryEntitlements()
        } catch {
            return mapStoreError(error)
        }
    }

    @MainActor
    private func handleShowManageSubscriptions(_ request: NSDictionary) async -> NSDictionary {
        guard let scene = resolveWindowScene(request) else {
            return makeError("billing-unavailable", "No active UIWindowScene available for subscription management", retryable: true)
        }
        do {
            try await AppStore.showManageSubscriptions(in: scene)
            return ["ok": true]
        } catch {
            return mapStoreError(error)
        }
    }

    @MainActor
    private func handlePresentOfferCodeRedemption(_ request: NSDictionary) async -> NSDictionary {
        if #available(iOS 16.0, *) {
            guard let scene = resolveWindowScene(request) else {
                return makeError("billing-unavailable", "No active UIWindowScene available for offer code redemption", retryable: true)
            }
            do {
                try await AppStore.presentOfferCodeRedemption(in: scene)
                return ["ok": true]
            } catch {
                return mapStoreError(error)
            }
        }
        return makeError("unsupported", "Offer code redemption sheet requires iOS 16 or later", retryable: false)
    }

    @MainActor
    private func resolveWindowScene(_ request: NSDictionary) -> UIWindowScene? {
        if let window = request["window"] as? UIWindow, let scene = window.windowScene {
            return scene
        }
        for scene in UIApplication.shared.connectedScenes {
            if let windowScene = scene as? UIWindowScene,
               windowScene.activationState == .foregroundActive {
                return windowScene
            }
        }
        return UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
    }

    private func encodeProduct(_ product: Product) -> [String: Any] {
        let currency = product.priceFormatStyle.currencyCode
        var dict: [String: Any] = [
            "id": product.id,
            "kind": encodeProductKind(product.type),
            "title": product.displayName,
            "description": product.description,
            "price": encodePrice(product.price, currency: currency, formatted: product.displayPrice),
        ]
        if let sub = product.subscription {
            var offers: [[String: Any]] = []
            let basePhase: [String: Any] = [
                "price": encodePrice(product.price, currency: currency, formatted: product.displayPrice),
                "periodUnit": encodePeriodUnit(sub.subscriptionPeriod.unit),
                "periodValue": sub.subscriptionPeriod.value,
                "cycleCount": 0,
                "recurrence": "infinite",
            ]
            offers.append([
                "offerToken": product.id,
                "kind": "base-plan",
                "pricingPhases": [basePhase],
            ])

            if let intro = sub.introductoryOffer {
                offers.append(encodeSubscriptionOffer(intro, kind: "introductory", currency: currency, basePhase: basePhase))
            }
            for promo in sub.promotionalOffers {
                offers.append(encodeSubscriptionOffer(promo, kind: "promotional", currency: currency, basePhase: basePhase))
            }
            dict["subscription"] = [
                "groupId": sub.subscriptionGroupID,
                "defaultPeriodUnit": encodePeriodUnit(sub.subscriptionPeriod.unit),
                "defaultPeriodValue": sub.subscriptionPeriod.value,
                "offers": offers,
            ]
        }
        return dict
    }

    private func encodeSubscriptionOffer(
        _ offer: Product.SubscriptionOffer,
        kind: String,
        currency: String,
        basePhase: [String: Any]
    ) -> [String: Any] {
        let recurrence: String
        let cycles: Int
        switch offer.paymentMode {
        case .freeTrial, .payUpFront:
            recurrence = "non-recurring"
            cycles = 1
        case .payAsYouGo:
            recurrence = "finite"
            cycles = offer.periodCount
        default:
            recurrence = "finite"
            cycles = offer.periodCount
        }
        let offerPhase: [String: Any] = [
            "price": encodePrice(offer.price, currency: currency, formatted: offer.displayPrice),
            "periodUnit": encodePeriodUnit(offer.period.unit),
            "periodValue": offer.period.value,
            "cycleCount": cycles,
            "recurrence": recurrence,
        ]
        var encoded: [String: Any] = [
            "offerToken": offer.id ?? kind,
            "kind": kind,
            "pricingPhases": [offerPhase, basePhase],
        ]
        if let id = offer.id {
            encoded["offerId"] = id
        }
        return encoded
    }

    private func encodePrice(_ decimal: Decimal, currency: String, formatted: String) -> [String: Any] {
        let scaled = NSDecimalNumber(decimal: decimal).multiplying(byPowerOf10: 6)
        return [
            "amountMicros": scaled.int64Value,
            "currencyCode": currency,
            "formatted": formatted,
        ]
    }

    private func encodeVerificationTransaction(
        _ verification: VerificationResult<Transaction>,
        requiresFinish: Bool
    ) async -> [String: Any] {
        let tx: Transaction
        let localStatus: String
        switch verification {
        case .verified(let verifiedTx):
            tx = verifiedTx
            localStatus = "verified"
        case .unverified(let unverifiedTx, _):
            tx = unverifiedTx
            localStatus = "failed"
        }

        let status: String = tx.revocationDate != nil ? "revoked" : "purchased"
        var dict: [String: Any] = [
            "providerId": "apple.storekit2",
            "transactionId": String(tx.id),
            "originalTransactionId": String(tx.originalID),
            "productId": tx.productID,
            "productKind": encodeProductKind(tx.productType),
            "quantity": tx.purchasedQuantity,
            "status": status,
            "environment": encodeEnvironment(tx),
            "ownership": encodeOwnership(tx.ownershipType),
            "purchaseTimeMs": Int64(tx.purchaseDate.timeIntervalSince1970 * 1000.0),
            "requiresFinish": requiresFinish && tx.revocationDate == nil,
            "verification": [
                "format": "apple-jws",
                "token": String(tx.id),
                "signedData": verification.jwsRepresentation,
                "signature": "",
                "signatureAlgorithm": "ES256",
                "localVerification": localStatus,
                "providerFields": [
                    "appBundleId": tx.appBundleID,
                ],
            ],
        ]
        if let exp = tx.expirationDate {
            dict["expirationTimeMs"] = Int64(exp.timeIntervalSince1970 * 1000.0)
        }
        if let rev = tx.revocationDate {
            dict["revocationTimeMs"] = Int64(rev.timeIntervalSince1970 * 1000.0)
        }
        if let token = tx.appAccountToken {
            dict["accountToken"] = token.uuidString
        }
        return dict
    }

    private func encodeEntitlement(_ verification: VerificationResult<Transaction>) async -> [String: Any] {
        let tx: Transaction
        let localStatus: String
        switch verification {
        case .verified(let verifiedTx):
            tx = verifiedTx
            localStatus = "verified"
        case .unverified(let unverifiedTx, _):
            tx = unverifiedTx
            localStatus = "failed"
        }

        var dict: [String: Any] = [
            "providerId": "apple.storekit2",
            "productId": tx.productID,
            "productKind": encodeProductKind(tx.productType),
            "transactionId": String(tx.id),
            "originalTransactionId": String(tx.originalID),
            "ownership": encodeOwnership(tx.ownershipType),
            "environment": encodeEnvironment(tx),
            "purchaseTimeMs": Int64(tx.purchaseDate.timeIntervalSince1970 * 1000.0),
            "verification": [
                "format": "apple-jws",
                "token": String(tx.id),
                "signedData": verification.jwsRepresentation,
                "signature": "",
                "signatureAlgorithm": "ES256",
                "localVerification": localStatus,
                "providerFields": [
                    "appBundleId": tx.appBundleID,
                ],
            ],
        ]
        if let exp = tx.expirationDate {
            dict["expirationTimeMs"] = Int64(exp.timeIntervalSince1970 * 1000.0)
        }
        if tx.productType == .autoRenewable, let subStatus = await tx.subscriptionStatus {
            if case .verified(let renewal) = subStatus.renewalInfo {
                dict["autoRenewEnabled"] = renewal.willAutoRenew
            }
        }
        return dict
    }

    private func encodeProductKind(_ type: Product.ProductType) -> String {
        switch type {
        case .consumable:
            return "consumable"
        case .nonConsumable:
            return "non-consumable"
        case .autoRenewable:
            return "auto-renewable"
        case .nonRenewable:
            return "non-renewable"
        default:
            return "consumable"
        }
    }

    private func encodePeriodUnit(_ unit: Product.SubscriptionPeriod.Unit) -> String {
        switch unit {
        case .day: return "day"
        case .week: return "week"
        case .month: return "month"
        case .year: return "year"
        @unknown default: return "month"
        }
    }

    private func encodeOwnership(_ ownership: Transaction.OwnershipType) -> String {
        switch ownership {
        case .purchased: return "purchased"
        case .familyShared: return "family-shared"
        default: return "unknown"
        }
    }

    private func encodeEnvironment(_ tx: Transaction) -> String {
        if #available(iOS 16.0, *) {
            switch tx.environment {
            case .production: return "production"
            case .sandbox: return "sandbox"
            case .xcode: return "local-test"
            default: return "unknown"
            }
        }
        return "unknown"
    }

    private func mapStoreError(_ error: Error) -> NSDictionary {
        if let skError = error as? StoreKitError {
            switch skError {
            case .userCancelled:
                return makeError("user-canceled", skError.localizedDescription, retryable: false)
            case .networkError:
                return makeError("network-error", skError.localizedDescription, retryable: true)
            case .notAvailableInStorefront:
                return makeError("product-not-found", skError.localizedDescription, retryable: false)
            case .notEntitled:
                return makeError("not-configured", skError.localizedDescription, retryable: false)
            case .systemError:
                return makeError("billing-unavailable", skError.localizedDescription, retryable: true)
            default:
                return makeError("platform-failure", skError.localizedDescription, retryable: false)
            }
        }
        if let purchaseError = error as? Product.PurchaseError {
            switch purchaseError {
            case .invalidQuantity, .invalidOfferIdentifier, .invalidOfferPrice, .invalidOfferSignature,
                 .missingOfferParameters:
                return makeError("invalid-argument", purchaseError.localizedDescription, retryable: false)
            case .productUnavailable:
                return makeError("product-not-found", purchaseError.localizedDescription, retryable: false)
            case .purchaseNotAllowed:
                return makeError("billing-unavailable", purchaseError.localizedDescription, retryable: false)
            case .ineligibleForOffer:
                return makeError("payment-declined", purchaseError.localizedDescription, retryable: false)
            @unknown default:
                return makeError("platform-failure", purchaseError.localizedDescription, retryable: false)
            }
        }
        let nsError = error as NSError
        return [
            "ok": false,
            "errorCode": "platform-failure",
            "errorMessage": nsError.localizedDescription,
            "providerCode": nsError.code,
            "retryable": false,
        ]
    }

    private func makeError(_ code: String, _ message: String, retryable: Bool) -> NSDictionary {
        return [
            "ok": false,
            "errorCode": code,
            "errorMessage": message,
            "retryable": retryable,
        ]
    }
}
