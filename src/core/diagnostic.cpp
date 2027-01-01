#include "diagnostic.h"
#include "core/i18n.h"
namespace clipsapp {
QStringList diagnosticFindings(const DiagnosticFacts& facts) {
    QStringList found;
    if (facts.lostShare >= 0.005) found << trText("La capture a perdu %1 % de ses images. %2").arg(QString::number(facts.lostShare * 100, 'f', 1).replace('.', englishUi() ? '.' : ','), facts.verdict).trimmed();
    if (!facts.recorders.isEmpty()) found << trText("%1 %2 en même temps que Clipsapp : deux enregistreurs se partagent l'encodeur de la carte graphique, et chacun peut faire perdre des images à l'autre. Fermez-le, ou coupez son enregistrement en arrière-plan.").arg(facts.recorders.join(QStringLiteral(", ")), facts.recorders.size() > 1 ? trText("sont ouverts") : trText("est ouvert"));
    if (facts.powerSaver) found << trText("L'économiseur d'énergie de Windows est actif : il bride le processeur et la carte graphique.");
    else if (facts.onBattery) found << trText("Le PC est sur batterie : le processeur et la carte graphique sont bridés par rapport au secteur.");
    if (facts.screenLost) found << trText("L'écran choisi est absent et aucun autre ne le remplace : les clips sont noirs jusqu'à son retour.");
    else if (!facts.standIn.isEmpty()) found << trText("L'écran choisi est absent : %1 est capturé à sa place jusqu'à son retour.").arg(facts.standIn);
    if (facts.screenTarget && facts.screenWidth > 0 && facts.clipWidth > 0) {
        if (facts.clipWidth > facts.screenWidth && facts.clipHeight > facts.screenHeight)
            found << trText("Le clip est enregistré en %1 × %2 alors que l'écran capturé fait %3 × %4 : l'image est agrandie, ce qui alourdit l'encodage et le fichier sans rien montrer de plus. Choisissez la taille de l'écran dans Réglages → Capture.").arg(facts.clipWidth).arg(facts.clipHeight).arg(facts.screenWidth).arg(facts.screenHeight);
        if (facts.screenHertz > 1 && facts.clipFps > facts.screenHertz + 1)
            found << trText("%1 FPS demandés pour un écran à %2 Hz : l'écran ne montre pas assez d'images, une partie de celles du clip sont des doublons.").arg(facts.clipFps).arg(facts.screenHertz);
        if (facts.screenHdr) found << trText("L'écran capturé est en HDR : les couleurs des clips, enregistrés en SDR, peuvent sembler délavées ou trop claires.");
    }
    if (!facts.screenAdapter.isEmpty() && !facts.captureAdapter.isEmpty() && facts.screenAdapter.compare(facts.captureAdapter, Qt::CaseInsensitive) != 0)
        found << trText("L'écran est branché sur « %1 » et la capture tourne sur « %2 » : chaque image passe d'une carte à l'autre, ce qui coûte du temps sur un PC à deux cartes graphiques. Dans Paramètres de Windows → Affichage → Graphiques, donnez à Clipsapp la carte de l'écran.").arg(facts.screenAdapter, facts.captureAdapter);
    if (facts.encoder.endsWith(QLatin1String("_mf"))) found << trText("L'encodeur passe par Windows (%1) : ni NVENC ni AMF n'ont pu s'ouvrir. Sur une carte NVIDIA ou AMD, le pilote est sans doute trop ancien ; ce chemin est plus lent.").arg(facts.encoder);
    if (facts.load.graphics >= 95) found << trText("La carte graphique est à %1 % à l'instant%2 : il ne reste presque rien pour convertir et encoder les images.").arg(facts.load.graphics).arg(facts.load.graphicsTop >= 5 && !facts.load.graphicsTopName.isEmpty() ? trText(", dont %1 % pour %2").arg(facts.load.graphicsTop).arg(facts.load.graphicsTopName) : QString());
    if (facts.load.processor >= 90) found << trText("Le processeur est à %1 % à l'instant : le fil de capture attend son tour.").arg(facts.load.processor);
    if (facts.load.memory >= 90) found << trText("La mémoire est occupée à %1 % : Windows déplace des données sur le disque, ce qui ralentit tout.").arg(facts.load.memory);
    if (facts.freeBytes >= 0 && facts.freeBytes < 5LL * 1073741824) found << trText("Il reste %1 Gio sur le disque des clips.").arg(QString::number(facts.freeBytes / 1073741824.0, 'f', 1).replace('.', englishUi() ? '.' : ','));
    return found;
}
}
