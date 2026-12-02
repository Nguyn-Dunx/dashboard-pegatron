# Generate the firmware network settings in the local build directory.
foreach(key WIFI_SSID WIFI_PASSWORD BROKER_IPV4 MQTT_PASSWORD)
    set(value "$ENV{PEGATRON_${key}}")
    if(value MATCHES "[\r\n]")
        message(FATAL_ERROR "PEGATRON_${key} must be a single line")
    endif()
    string(REPLACE "\\" "\\\\" value "${value}")
    string(REPLACE "\"" "\\\"" value "${value}")
    set(PEGATRON_${key} "${value}")
endforeach()

string(STRIP "$ENV{PEGATRON_MQTT_PORT}" PEGATRON_BROKER_PORT)
if(PEGATRON_BROKER_PORT STREQUAL "")
    set(PEGATRON_BROKER_PORT 1883)
endif()
if(NOT PEGATRON_BROKER_PORT MATCHES "^[1-9][0-9]*$" OR PEGATRON_BROKER_PORT GREATER 65535)
    message(FATAL_ERROR "PEGATRON_MQTT_PORT must be an integer between 1 and 65535")
endif()

# A saved Wi-Fi selection belongs to the network profile of the UF2 that created it.
string(SHA256 profile_hash
       "${PEGATRON_WIFI_SSID}\n${PEGATRON_WIFI_PASSWORD}\n${PEGATRON_BROKER_IPV4}\n${PEGATRON_BROKER_PORT}")
string(SUBSTRING "${profile_hash}" 0 16 PEGATRON_WIFI_PROFILE_ID)

foreach(station 1 2)
    set(key "PEGATRON_REFERENCE_${station}_MM")
    set(${key} "0" CACHE STRING "Measured empty-belt reference, 0 means unknown")
    if(NOT "${${key}}" MATCHES "^(0|[1-9][0-9]*)$" OR ${${key}} GREATER 2000)
        message(FATAL_ERROR "${key} must be an integer between 0 and 2000")
    endif()
endforeach()

configure_file("${CMAKE_CURRENT_LIST_DIR}/pegatron_local_config.h.in"
               "${CMAKE_CURRENT_BINARY_DIR}/pegatron_local_config.h" @ONLY)

