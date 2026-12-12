#include <string.h>
#include "wifi_profiles.h"

bool wifi_credentials_valid(const char *ssid, const char *password)
{
    if (!ssid || !password) return false;
    size_t n = strnlen(ssid, WIFI_SSID_SIZE), p = strnlen(password, WIFI_PASSWORD_SIZE);
    if (!n || n >= WIFI_SSID_SIZE || p >= WIFI_PASSWORD_SIZE || (p && p < 8)) return false;
    for (size_t i = 0; i < n; i++) if ((unsigned char)ssid[i] < 32 || (unsigned char)ssid[i] == 127) return false;
    for (size_t i = 0; i < p; i++) if ((unsigned char)password[i] < 32 || (unsigned char)password[i] > 126) return false;
    return true;
}

bool wifi_profiles_valid(const wifi_profiles_t *profiles)
{
    if (!profiles || profiles->version != WIFI_PROFILE_VERSION || profiles->count > WIFI_PROFILE_MAX) return false;
    for (unsigned i = 0; i < profiles->count; i++) {
        if (!wifi_credentials_valid(profiles->items[i].ssid, profiles->items[i].password)) return false;
        for (unsigned j = 0; j < i; j++) if (!strcmp(profiles->items[i].ssid, profiles->items[j].ssid)) return false;
    }
    return true;
}

bool wifi_profiles_put(wifi_profiles_t *profiles, const wifi_profile_t *profile)
{
    if (!wifi_profiles_valid(profiles) || !profile || !wifi_credentials_valid(profile->ssid, profile->password)) return false;
    unsigned index = 0;
    while (index < profiles->count && strcmp(profiles->items[index].ssid, profile->ssid)) index++;
    if (index == profiles->count && profiles->count == WIFI_PROFILE_MAX) return false;
    wifi_profile_t value = *profile; /* Also supports an input aliasing a stored entry. */
    if (index == profiles->count) profiles->count++;
    for (unsigned i = index; i; i--) profiles->items[i] = profiles->items[i - 1];
    profiles->items[0] = value;
    return true;
}

bool wifi_profiles_remove(wifi_profiles_t *profiles, unsigned index)
{
    if (!wifi_profiles_valid(profiles) || index >= profiles->count) return false;
    for (unsigned i = index; i + 1 < profiles->count; i++) profiles->items[i] = profiles->items[i + 1];
    memset(&profiles->items[--profiles->count], 0, sizeof(profiles->items[0]));
    return true;
}
