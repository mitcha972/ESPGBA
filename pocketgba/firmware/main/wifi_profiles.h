#pragma once
#include <stdbool.h>
#include <stdint.h>
#define WIFI_PROFILE_MAX 4
#define WIFI_SSID_SIZE 33
#define WIFI_PASSWORD_SIZE 64
#define WIFI_PROFILE_VERSION 1
typedef struct { char ssid[WIFI_SSID_SIZE], password[WIFI_PASSWORD_SIZE]; } wifi_profile_t;
typedef struct { uint32_t version, count; wifi_profile_t items[WIFI_PROFILE_MAX]; } wifi_profiles_t;
bool wifi_credentials_valid(const char *ssid, const char *password);
bool wifi_profiles_valid(const wifi_profiles_t *profiles);
/* Most recently confirmed connection comes first. Full stores never evict silently. */
bool wifi_profiles_put(wifi_profiles_t *profiles, const wifi_profile_t *profile);
bool wifi_profiles_remove(wifi_profiles_t *profiles, unsigned index);
