load("@rules_cc//cc:cc_test.bzl", "cc_test")

_GTEST_DEPS = [
    "@googletest//:gtest",
    "@googletest//:gtest_main",
]

cc_test(
    name = "message_matcher",
    srcs = ["test_dltmessagematcher.cpp"],
    deps = [
        "//qdlt:message",
        "//qdlt:message_matcher",
    ] + _GTEST_DEPS,
)

cc_test(
    name = "control_message",
    srcs = [
        "test_dltctrlmsg.cpp",
    ],
    deps = [
        "//qdlt:control_message",
        "@rules_qt//:qt_core",
    ] + _GTEST_DEPS,
)

cc_test(
    name = "argument",
    srcs = [
        "test_qdltargument.cpp",
    ],
    deps = [
        "//qdlt:argument",
        "@rules_qt//:qt_core",
    ] + _GTEST_DEPS,
)

cc_test(
    name = "message_wrapper",
    srcs = ["test_qdltmsgwrapper.cpp"],
    deps = [
        "//qdlt:dlt_common",
        "//qdlt:message_wrapper",
    ] + _GTEST_DEPS,
)

cc_test(
    name = "file",
    srcs = [
        "test_qdltfile.cpp",
    ],
    deps = [
        "//qdlt:file",
        "//qdlt:message_store",
        "@rules_qt//:qt_core",
    ] + _GTEST_DEPS,
)

cc_test(
    name = "plugin_manager",
    srcs = ["test_qdltpluginmanager.cpp"],
    deps = [
        "//qdlt:plugin",
        "//qdlt:plugin_manager",
    ] + _GTEST_DEPS,
)
