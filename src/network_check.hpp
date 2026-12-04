#pragma once

enum class Check { portalPage, internetAccess, loginPreview, scheduledLogin, manualLogin, storedLogin };
// Latest external connectivity check, shared by USB, the button and display code.
enum class AccessState { untested, checking, online, captive, wouldLogin, unknown };
struct AccessReport {
    using Detail = char[40];
    AccessState state;
    Detail link, dhcp, dns, https, http;
};

const AccessReport &accessReport();
AccessState accessState();
bool networkCheckBusy();
const char *loginDisplay();
const char *ntpDisplay(); // Last clock bootstrap in this boot.
void startNetworkCheck(Check check);
void pollNetworkCheck();
void submitLoginData(const char *payload);
void cancelLogin();
