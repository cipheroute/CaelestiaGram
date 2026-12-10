#pragma once

#include <QtCore/QString>

#include <optional>

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Caelestia::E2EE {

inline constexpr auto kPrefix = "🔒cg1:";

[[nodiscard]] bool HasKey(uint64 peerId);
[[nodiscard]] QString KeyFor(uint64 peerId);
void SetKey(uint64 peerId, const QString &passphrase);
[[nodiscard]] QString GenerateRandomKey();
[[nodiscard]] std::optional<QString> Encrypt(uint64 peerId, const QString &plain);
[[nodiscard]] std::optional<QString> Decrypt(uint64 peerId, const QString &cipher);
void ShowKeyBox(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

} // namespace Caelestia::E2EE
