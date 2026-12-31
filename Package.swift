// swift-tools-version: 5.9
// SPDX-License-Identifier: GPL-3.0-or-later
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
