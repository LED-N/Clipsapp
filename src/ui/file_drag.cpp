#include "file_drag.h"
#include "core/i18n.h"
#include "theme.h"
#include <QDrag>
#include <QFileInfo>
#include <QMimeData>
#include <QPainter>
#include <QSet>
#include <QWindow>
#include <QApplication>
#ifdef Q_OS_WIN
#include <QDir>
#include <shlobj.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <uiautomationclient.h>
#include <vector>
#endif

namespace clipsapp {
namespace {
QPixmap dragCard(const QWindow* source, const QList<QUrl>& urls,bool discord) {
    const auto ratio = source->devicePixelRatio(); QPixmap card(QSize(320, 58) * ratio); card.setDevicePixelRatio(ratio); card.fill(Qt::transparent);
    QPainter painter(&card); painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(tk::raised); painter.setPen(QPen(tk::accent, 1)); painter.drawRoundedRect(QRectF(1, 1, 318, 56), 8, 8);
    painter.setFont(uiFont(13, QFont::DemiBold)); painter.setPen(tk::text);
    const auto title = urls.size() == 1 ? QFileInfo(urls.first().toLocalFile()).fileName() : trText("%1 fichiers").arg(urls.size());
    painter.drawText(QRect(14, 7, 292, 22), Qt::AlignVCenter, painter.fontMetrics().elidedText(title, Qt::ElideRight, 292));
    painter.setFont(uiFont(12)); painter.setPen(tk::accent); painter.drawText(QRect(14, 30, 292, 20), Qt::AlignVCenter, discord?trText("Déposer dans Discord"):trText("Copier sans déplacer l’original"));
    return card;
}
}
QList<QUrl> existingFileUrls(const QStringList& paths) {
    QList<QUrl> urls; QSet<QString> seen;
    for (const auto& entry : paths) {
        const QFileInfo file(entry);
        if (!file.isFile() || !file.isReadable()) continue;
        const auto path = file.absoluteFilePath(); if (seen.contains(path)) continue;
        seen.insert(path); urls.append(QUrl::fromLocalFile(path));
    }
    return urls;
}
#ifdef Q_OS_WIN
namespace {
// Windows 11 brings an application forward when a dragged file rests on its taskbar button, but not
// on every machine (not here, from the Explorer either). The drag does it itself: resting there a
// moment, the button is read through UI Automation and the window of its application comes up.
class TaskbarHover {
public:
    TaskbarHover() {
        // CUIAutomation and IUIAutomation, spelled out: MinGW does not define them.
        const CLSID automation{0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
        const IID client{0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
        if (FAILED(CoCreateInstance(automation, nullptr, CLSCTX_INPROC_SERVER, client, reinterpret_cast<void**>(&s_automation)))) s_automation = nullptr;
        s_button.clear(); s_since = 0; s_done = false; m_timer = SetTimer(nullptr, 0, 120, &TaskbarHover::tick);
    }
    ~TaskbarHover() { if (m_timer) KillTimer(nullptr, m_timer); if (s_automation) s_automation->Release(); s_automation = nullptr; }
private:
    static void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD) {
        POINT cursor{}; if (!s_automation || !GetCursorPos(&cursor)) return;
        wchar_t kind[64] = {}; GetClassNameW(GetAncestor(WindowFromPoint(cursor), GA_ROOT), kind, 64);
        if (wcscmp(kind, L"Shell_TrayWnd") != 0 && wcscmp(kind, L"Shell_SecondaryTrayWnd") != 0) { s_button.clear(); return; }
        IUIAutomationElement* element = nullptr; if (FAILED(s_automation->ElementFromPoint(cursor, &element)) || !element) return;
        BSTR name = nullptr, id = nullptr; element->get_CurrentName(&name); element->get_CurrentAutomationId(&id); element->Release();
        const auto text = name ? QString::fromWCharArray(name) : QString(), appId = id ? QString::fromWCharArray(id) : QString(); SysFreeString(name); SysFreeString(id);
        const auto button = appId + QLatin1Char('|') + text;
        if (button != s_button) { s_button = button; s_since = GetTickCount64(); s_done = false; return; }
        if (s_done || text.isEmpty() || GetTickCount64() - s_since < 700) return;
        s_done = true; if (const auto window = windowFor(text, appId)) bringForward(window);
    }
    // « Discord - 1 fenêtre en cours d'exécution »: the application is named first; the id of the button
    // often holds the name of its program (« Appid: com.squirrel.Discord.Discord »).
    static HWND windowFor(const QString& text, const QString& appId) {
        struct Search { QString app, id; HWND best = nullptr; int score = 0; } search{text.section(QStringLiteral(" - "), 0, 0).trimmed(), appId};
        EnumWindows([](HWND window, LPARAM data) -> BOOL {
            auto& search = *reinterpret_cast<Search*>(data);
            if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) || (GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
            BOOL cloaked = FALSE; DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)); if (cloaked) return TRUE;
            DWORD process = 0; GetWindowThreadProcessId(window, &process); if (process == GetCurrentProcessId()) return TRUE;
            wchar_t title[256] = {}; GetWindowTextW(window, title, 256); const auto caption = QString::fromWCharArray(title); if (caption.isEmpty()) return TRUE;
            QString program;
            if (const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
                wchar_t path[MAX_PATH] = {}; DWORD size = MAX_PATH; if (QueryFullProcessImageNameW(handle, 0, path, &size)) program = QFileInfo(QString::fromWCharArray(path)).completeBaseName();
                CloseHandle(handle);
            }
            int score = 0;
            if (!program.isEmpty() && search.id.contains(program, Qt::CaseInsensitive)) score += 3;
            if (!program.isEmpty() && (search.app.startsWith(program, Qt::CaseInsensitive) || program.startsWith(search.app, Qt::CaseInsensitive))) score += 2;
            if (!search.app.isEmpty() && caption.contains(search.app, Qt::CaseInsensitive)) score += 1;
            // The windows come from the front: on a tie, the one seen last stays chosen.
            if (score > search.score) { search.score = score; search.best = window; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.best;
    }
    static void bringForward(HWND window) {
        if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
        // Once another application is in front, Windows may refuse the plain request: the switch of Alt+Tab is asked then.
        if (!SetForegroundWindow(window)) SwitchToThisWindow(window, TRUE);
    }
    inline static IUIAutomation* s_automation = nullptr; inline static QString s_button; inline static ULONGLONG s_since = 0; inline static bool s_done = false;
    UINT_PTR m_timer = 0;
};
// The drag of the Explorer itself: a shell data object with its drag image. Only this one lets the
// taskbar of Windows 11 bring forward the application hovered, Discord say, before the file is dropped.
bool shellFileDrag(QWindow* source, const QList<QUrl>& urls, const QPixmap& card) {
    std::vector<PIDLIST_ABSOLUTE> items;
    const auto release = [&items] { for (auto* item : items) CoTaskMemFree(item); };
    for (const auto& url : urls) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (FAILED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(url.toLocalFile()).utf16()), nullptr, &item, 0, nullptr))) { release(); return false; }
        items.push_back(item);
    }
    IShellItemArray* array = nullptr; IDataObject* data = nullptr;
    const bool made = SUCCEEDED(SHCreateShellItemArrayFromIDLists(UINT(items.size()), const_cast<PCIDLIST_ABSOLUTE_ARRAY>(items.data()), &array))
        && SUCCEEDED(array->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)));
    if (array) array->Release();
    release();
    if (!made) { if (data) data->Release(); return false; }
    IDragSourceHelper* helper = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&helper)))) {
        const auto image = card.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        SHDRAGIMAGE picture{}; picture.sizeDragImage = {image.width(), image.height()}; picture.ptOffset = {18, 18}; picture.crColorKey = CLR_NONE;
        picture.hbmpDragImage = image.toHBITMAP();
        // On success the helper owns the picture; otherwise it is ours to delete.
        if (picture.hbmpDragImage && FAILED(helper->InitializeFromBitmap(&picture, data))) DeleteObject(picture.hbmpDragImage);
        helper->Release();
    }
    DWORD effect = DROPEFFECT_NONE; const auto window = reinterpret_cast<HWND>(source->winId());
    TaskbarHover hover;
    const bool done = SUCCEEDED(SHDoDragDrop(window, data, nullptr, DROPEFFECT_COPY, &effect));
    data->Release();
    // The drag kept the release of the button for itself: the window is given it, or it would still think the button down.
    POINT cursor{}; GetCursorPos(&cursor); ScreenToClient(window, &cursor);
    PostMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(WORD(short(cursor.x)), WORD(short(cursor.y))));
    return done;
}
}
#endif
bool startWindowDrag(QWindow* source, const QList<QUrl>& urls,bool discord) {
    if (!source || urls.isEmpty()) return false;
    const auto card=dragCard(source,urls,discord);
#ifdef Q_OS_WIN
    if (shellFileDrag(source, urls, card)) return true;
#endif
    auto* data = new QMimeData; data->setUrls(urls);
    auto* drag = new QDrag(source); drag->setMimeData(data); drag->setPixmap(card); drag->setHotSpot({18, 18});
    // Copy-only native drag: no file contents in RAM, no move or source-row
    // removal, including when the target asks for a move or the user cancels.
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    drag->deleteLater(); return true;
}

}
