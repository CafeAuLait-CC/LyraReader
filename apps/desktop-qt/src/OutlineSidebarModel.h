#pragma once
#include <QAbstractListModel>
#include <QVariantList>
#include <optional>

// Native sidebar presentation state, retained by its tab's ReaderController. PDF
// destinations and paper/viewport coordinate conversion remain in the shared engine.
class OutlineSidebarModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int currentEntry READ currentEntry NOTIFY currentEntryChanged)
    Q_PROPERTY(qulonglong revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
public:
    enum Role { EntryId=Qt::UserRole+1, Title, TargetPage, TargetY, Depth,
                HasChildren, Expanded, CurrentSection, Navigable, ParentEntry };
    explicit OutlineSidebarModel(QObject *parent=nullptr):QAbstractListModel(parent){}
    int rowCount(const QModelIndex &parent={})const override{return parent.isValid()?0:int(m_visible.size());}
    QVariant data(const QModelIndex &index,int role)const override;
    QHash<int,QByteArray> roleNames()const override;
    int currentEntry()const{return m_current;}
    int activeEntry()const{return m_active;}
    qulonglong revision()const{return m_revision;}
    QString notice()const{return m_notice;}
    void setEntries(const QVariantList &entries);
    Q_INVOKABLE void setPosition(int page,double y);
    Q_INVOKABLE bool toggle(int entry);
    Q_INVOKABLE int rowForEntry(int entry)const;
    Q_INVOKABLE int entryForRow(int row)const;
    Q_INVOKABLE QVariantMap entry(int id)const;
signals:
    void currentEntryChanged();
    void revisionChanged();
    void noticeChanged();
private:
    struct Node {QString title;int sourceDepth=0,parent=-1,depth=0;std::optional<int> page;double y=0;bool children=false,expanded=false,tracking=true;};
    struct Target {int page,id;double y;};
    QList<int> visibleEntries()const;
    void indexVisible();
    void selectCurrent();
    void updateActive();
    QVariantList m_entries;
    QList<Node> m_nodes;
    QList<Target> m_targets;
    QList<int> m_visible,m_visibleIndex;
    int m_page=-1,m_active=-1,m_current=-1;
    double m_y=0;
    qulonglong m_revision=0;
    QString m_notice;
};
