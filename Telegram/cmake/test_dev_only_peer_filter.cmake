# This file is part of Telegram Desktop,
# the official desktop application for the Telegram messaging service.
#
# For license and copyright information please follow this link:
# https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL

add_executable(test_dev_only_peer_filter)
init_non_host_target(test_dev_only_peer_filter "(tests)")

target_precompile_headers(test_dev_only_peer_filter
PRIVATE
    ${src_loc}/tests/test_dev_only_peer_filter_pch.h
)
nice_target_sources(test_dev_only_peer_filter ${src_loc}
PRIVATE
    core/dev_only_peer_filter.cpp
    core/dev_only_peer_filter.h
    data/data_peer_id.h
    tests/test_dev_only_peer_filter.cpp
    tests/test_dev_only_peer_filter_pch.h
)

target_include_directories(test_dev_only_peer_filter
PRIVATE
    ${src_loc}
)

target_link_libraries(test_dev_only_peer_filter
PRIVATE
    desktop-app::lib_tl
    desktop-app::lib_base
)

set_target_properties(test_dev_only_peer_filter PROPERTIES
    EXCLUDE_FROM_ALL TRUE
    EXCLUDE_FROM_DEFAULT_BUILD TRUE
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_dev_only_peer_filter
)
