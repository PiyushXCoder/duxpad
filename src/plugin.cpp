#include "controller.h"
#include "drive.h"
#include "files.h"
#include <QQmlExtensionPlugin>
#include <QQuickTextDocument>
#include <qqml.h>

class DuxpadNative : public QQmlExtensionPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override
    {
        qmlRegisterType<DocumentController>(uri, 1, 0, "DocumentController");
        qmlRegisterType<Files>(uri, 1, 0, "Files");
        // One for the whole shell: the settings page shows what the daemon is doing.
        qmlRegisterSingletonType<Drive>(uri, 1, 0, "Drive", [](QQmlEngine *, QJSEngine *) -> QObject * { return new Drive; });
    }
};
#include "plugin.moc"
