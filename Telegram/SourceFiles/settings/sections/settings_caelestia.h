/*
This file is part of CaelestiaGram.
*/
#pragma once

#include "settings/settings_common.h"

namespace Main {
class Session;
} // namespace Main

namespace Settings {

[[nodiscard]] Type CaelestiaId();
[[nodiscard]] Type CaelestiaAppearanceId();
[[nodiscard]] Type CaelestiaNavigationId();
[[nodiscard]] Type CaelestiaPrivacyId();
[[nodiscard]] Type CaelestiaGhostId();
[[nodiscard]] Type CaelestiaDeletedId();
[[nodiscard]] Type CaelestiaStreamerId();
[[nodiscard]] Type CaelestiaChatsId();
[[nodiscard]] Type CaelestiaMediaId();
[[nodiscard]] Type CaelestiaTranslateId();
[[nodiscard]] Type CaelestiaProfilesId();
[[nodiscard]] Type CaelestiaSystemId();
[[nodiscard]] Type CaelestiaInnovationsId();
[[nodiscard]] Type CaelestiaSearchId();
[[nodiscard]] bool IsCaelestiaSection(Type type);
void ScheduleIdleWarmUp(not_null<Main::Session*> session);

} // namespace Settings
