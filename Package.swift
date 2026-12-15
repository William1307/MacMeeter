// swift-tools-version:5.9
// MacMeeter: SwiftUI app + C++ engine. Build with `swift build`, run with `swift run`.
// The engine tests use CMake (see engine/CMakeLists.txt).
import PackageDescription

let package = Package(
    name: "MacMeeter",
    platforms: [.macOS(.v13)],
    products: [
        .executable(name: "MacMeeter", targets: ["MacMeeter"]),
    ],
    targets: [
        .target(
            name: "MacMeeterEngine",
            path: "engine",
            exclude: ["tests", "CMakeLists.txt"],
            sources: ["src"],
            publicHeadersPath: "include",
            linkerSettings: [
                .linkedFramework("CoreAudio"),
                .linkedFramework("CoreFoundation"),
                .linkedLibrary("c++"),
            ]
        ),
        .executableTarget(
            name: "MacMeeter",
            dependencies: ["MacMeeterEngine"],
            path: "Sources/MacMeeter",
            linkerSettings: [
                .linkedFramework("AVFoundation"),
            ]
        ),
    ],
    cxxLanguageStandard: .cxx17
)
