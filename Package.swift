// swift-tools-version: 5.9
// SPDX-License-Identifier: Apache-2.0
import PackageDescription

let package = Package(
    name: "Bedhold",
    products: [.library(name: "Bedhold", targets: ["Bedhold"])],
    targets: [
        .target(name: "CBedhold", linkerSettings: [.linkedLibrary("m")]),
        .target(name: "Bedhold", dependencies: ["CBedhold"]),
        .testTarget(name: "BedholdTests", dependencies: ["Bedhold"], path: "tests/BedholdTests")
    ],
    cLanguageStandard: .c11
)
