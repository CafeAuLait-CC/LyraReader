#pragma once
#include "ChatGptAccounts.h"
#include "CredentialStore.h"
#include "RasterJobs.h"
#include "WorkspaceController.h"
#include <QList>
#include <QMap>
#include <QPair>
#include <QQuickItem>
#include <QSettings>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <functional>
#include <utility>

// Exercise the production copy command without reading or replacing a user's clipboard.
class RecordingClipboardWorkspace final : public WorkspaceController {
public:
    QString copied;
    int copies=0;
    void copyText(const QString &text) override {copied=text;++copies;}
};

// Observe real native property signals for synchronous destruction/rebinding checks.
class NativeScrollSignalAction final : public QObject {
    Q_OBJECT
public:
    std::function<void()> callback;
public slots:
    void trigger() { if (callback) callback(); }
};

// Isolated Checks settings retain both values and the original absence of owned keys.
class ReadingPreferenceGuard final {
public:
    ReadingPreferenceGuard() {
        QSettings settings;
        for(const auto &key:{"appearance","paper","ai","aiOutputLanguage","aiReviewBeforeSending","aiPrereadingPolicy","reduceMotion","auxiliarySettingsGeometry","lyra.regionConversationStyle","focusZoomPercent","splitFocusZoomPercent"}) {
            const auto full=QStringLiteral("reader/preferences/")+QLatin1String(key);
            m_values.insert(full,{settings.contains(full),settings.value(full)});
        }
    }
    ~ReadingPreferenceGuard() {
        QSettings settings;
        for(auto it=m_values.cbegin();it!=m_values.cend();++it) {
            if(it.value().first)settings.setValue(it.key(),it.value().second);
            else settings.remove(it.key());
        }
    }
private:
    QMap<QString,QPair<bool,QVariant>> m_values;
};
class ReadingPresetObserver final : public QObject {
    Q_OBJECT
public:
    std::function<void()> callback;
public slots:
    void notify() {callback();}
};


class FilePickerModelFixture final : public QObject {
    Q_OBJECT
    Q_PROPERTY(State status READ status NOTIFY statusChanged)
    Q_PROPERTY(QUrl folder READ folder CONSTANT)
public:
    enum State { Loading, Ready };Q_ENUM(State)
    State status() const {return Ready;}
    QUrl folder() const {return QUrl(QStringLiteral("file:///synthetic-picker-readiness"));}
signals:
    void statusChanged();
};
class FilePickerListFixture final : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QObject *model READ model CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
public:
    FilePickerListFixture(QObject *model,QQuickItem *parent):QQuickItem(parent),m_model(model) {setObjectName("fileDialogListView");}
    QObject *model() const {return m_model;}
    int count() const {return m_count;}
    int currentIndex() const {return m_index;}
    void setRows(int count) {m_count=count;emit countChanged();}
    void setCurrentIndex(int index) {if(m_index==index)return;m_index=index;emit currentIndexChanged();}
signals:
    void countChanged();
    void currentIndexChanged();
private:
    QObject *m_model;
    int m_count=0,m_index=-1;
};

class FakeCredentialStore final : public CredentialStore {
public:
    struct Request { VaultOperation operation; QString key,secret; Completion complete; };
    QList<Request> requests;
    void reply(int index,const QString &secret={},const QString &error={}) {
        auto completion=std::move(requests[index].complete);completion(secret,error);
    }
protected:
    void startVault(VaultOperation operation,const QString &key,const QString &secret,Completion completion) override {
        requests.append({operation,key,secret,std::move(completion)});
    }
};

class ChatGptPreferenceGuard {
public:
    ChatGptPreferenceGuard() {
        QSettings settings;
        for(const auto &key:keys())m_saved.insert(key,settings.value(key));
    }
    ~ChatGptPreferenceGuard() {
        QSettings settings;
        for(auto it=m_saved.cbegin();it!=m_saved.cend();++it)
            if(it.value().isValid())settings.setValue(it.key(),it.value());else settings.remove(it.key());
        settings.sync();ChatGptAccounts::instance()->refreshConnection();
    }
    static QStringList keys() {return {"chatGptPlan/accounts","chatGptPlan/selected","chatGptPlan/useForChat",
        "chatGptPlan/useForSelection","chatGptPlan/useForLayeredSummaries","chatGptPlan/useForWholeDocument","chatGptPlan/connectionMode"};}
private:
    QVariantMap m_saved;
};

// Reserve a real raster admission slot without starting a worker. Cleanup balances the
// counters even when a test assertion returns before it explicitly releases the slot.
struct HeldRasterAdmission {
    RasterJobs::Handle ticket=RasterJobs::enqueue();
    void release(){if(ticket){RasterJobs::Run completed(std::move(ticket));}}
    ~HeldRasterAdmission(){release();}
};
