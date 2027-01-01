#pragma once
#include <QString>
namespace clipsapp {
QString safeGameFolder(QString name);
// The name of the game a program is, from where it is installed, what it says of itself and the title of
// its window. Empty for the programs known not to be games (browsers, launchers, tools of Windows…).
QString gameNameFromApplication(const QString& executable, const QString& title, const QString& product = {});
// A name as a folder and a filter show it: without the marks of its publisher nor a colon Windows
// refuses in a folder. « EA SPORTS FC™ 27 » is « EA SPORTS FC 27 », « ARK: Survival Ascended » « ARK Survival Ascended ».
QString cleanGameName(QString name);
// What two spellings of one game share: its letters and its digits. « ARK_ Survival Ascended », made by
// an older version, and « ARK Survival Ascended » are the same folder.
QString gameKey(const QString& name);
// A program as it is followed from one update to the next: its path, in small letters, without the
// folders that only name a version (« Roblox/Versions/version-2c6f…/ » changes at every update).
QString programKey(const QString& path);
// Whether where a program is installed, or how it is named, says it is a game: put there by a store
// (Steam, Epic, Xbox, Riot, EA, Ubisoft, GOG, Rockstar…) or built as the games of an engine are.
bool installedAsGame(const QString& executable);
// The name a Steam manifest (« appmanifest_….acf ») gives the game installed in this folder of
// « steamapps/common »; empty when the manifest is that of another folder.
QString steamManifestName(const QString& manifest, const QString& installFolder);
}
