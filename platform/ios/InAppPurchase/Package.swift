// swift-tools-version: 5.9

import PackageDescription

let package = Package(
    name: "Lib-InAppPurchase",
    platforms: [
        .iOS(.v15),
    ],
    products: [
        .library(
            name: "InAppPurchase",
            targets: ["InAppPurchase"]
        ),
    ],
    targets: [
        .target(name: "InAppPurchase"),
    ]
)
