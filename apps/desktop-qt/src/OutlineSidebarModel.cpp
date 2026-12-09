#include "OutlineSidebarModel.h"
#include <algorithm>
#include <cmath>
#include <QPointer>

QHash<int,QByteArray> OutlineSidebarModel::roleNames()const {
    return {{EntryId,"entryId"},{Title,"title"},{TargetPage,"targetPage"},{TargetY,"targetY"},
            {Depth,"depth"},{HasChildren,"hasChildren"},{Expanded,"expanded"},
            {CurrentSection,"currentSection"},{Navigable,"navigable"},{ParentEntry,"parentEntry"}};
}
QVariant OutlineSidebarModel::data(const QModelIndex &index,int role)const {
    if(!index.isValid() || index.row()<0 || index.row()>=m_visible.size())return {};
    const int id=m_visible[index.row()];const auto &n=m_nodes[id];
    switch(role) {
    case EntryId:return id;
    case Title: {
        if(n.title.size()<=4096)return n.title;
        const int end=n.title[4095].isHighSurrogate()?4095:4096;
        return n.title.left(end)+QChar(0x2026);
    }
    case TargetPage:return n.page?QVariant(*n.page):QVariant{};
    case TargetY:return n.y;
    case Depth:return n.depth;
    case HasChildren:return n.children;
    case Expanded:return n.expanded;
    case CurrentSection:return id==m_current;
    case Navigable:return n.page.has_value();
    case ParentEntry:return n.parent;
    default:return {};
    }
}
QList<int> OutlineSidebarModel::visibleEntries()const {
    QList<int> result;QList<bool> visible(m_nodes.size(),false);
    for(int i=0;i<m_nodes.size();++i) {
        const auto &n=m_nodes[i];
        visible[i]=n.parent<0 || (visible[n.parent] && m_nodes[n.parent].expanded);
        if(visible[i])result.append(i);
    }
    return result;
}
void OutlineSidebarModel::indexVisible() {
    m_visibleIndex.fill(-1,m_nodes.size());
    for(int row=0;row<m_visible.size();++row)m_visibleIndex[m_visible[row]]=row;
}
int OutlineSidebarModel::rowForEntry(int id)const{return id>=0 && id<m_visibleIndex.size()?m_visibleIndex[id]:-1;}
int OutlineSidebarModel::entryForRow(int row)const{return row>=0 && row<m_visible.size()?m_visible[row]:-1;}
QVariantMap OutlineSidebarModel::entry(int id)const {
    if(id<0 || id>=m_nodes.size())return {};
    const auto &n=m_nodes[id];
    return {{"id",id},{"page",n.page?QVariant(*n.page):QVariant{}},{"y",n.y},
            {"parent",n.parent},{"hasChildren",n.children},{"expanded",n.expanded},{"navigable",n.page.has_value()}};
}
void OutlineSidebarModel::setEntries(const QVariantList &entries) {
    if(entries==m_entries)return;
    QPointer<OutlineSidebarModel> alive(this);beginResetModel();if(!alive)return;
    m_entries=entries;m_nodes.clear();m_targets.clear();m_visible.clear();m_visibleIndex.clear();
    m_active=-1;if(entries.isEmpty()){m_page=-1;m_y=0;}const auto priorNotice=m_notice;m_notice.clear();
    // This is a bounded native widget projection, not a new PDF parsing limit.
    // Retain the complete source list; an oversized outline never allocates UI nodes.
    if(entries.size()>65536)m_notice=tr("The document outline is too large to display.");
    else {
        QList<int> parents;m_nodes.reserve(entries.size());m_targets.reserve(entries.size());
        for(int i=0;i<entries.size();++i) {
            const auto e=entries[i].toMap();Node n;n.title=e.value("title").toString();
            bool validDepth=false;n.sourceDepth=e.value("depth").toInt(&validDepth);
            // A missing/negative presentation level is a root, matching the native baseline.
            if(!validDepth || n.sourceDepth<0)n.sourceDepth=0;
            while(!parents.isEmpty() && m_nodes[parents.last()].sourceDepth>=n.sourceDepth)parents.removeLast();
            n.parent=parents.isEmpty()?-1:parents.last();n.depth=int(parents.size());
            if(n.parent>=0)m_nodes[n.parent].children=true;
            if(!e.value("page").isNull()) {
                bool validPage=false;const int page=e.value("page").toInt(&validPage);
                if(validPage && page>=0)n.page=page;
            }
            const auto destination=e.value("y_pt");bool validY=false;const double y=destination.toDouble(&validY);
            // An unspecified/non-finite outline height means the beginning of that page.
            // This is display matching only; the original destination remains in the engine.
            if(validY && std::isfinite(y))n.y=std::max(0.,y);
            n.tracking=!e.value("is_bookmark_subtree").toBool() && e.value("bookmark_id").isNull();
            if(n.page && n.tracking)m_targets.append({*n.page,i,n.y});
            if(n.title.size()>4096)m_notice=tr("Some outline titles are abbreviated for display.");
            m_nodes.append(std::move(n));parents.append(i);
        }
        std::sort(m_targets.begin(),m_targets.end(),[](const Target &a,const Target &b){
            if(a.page!=b.page)return a.page<b.page;
            if(a.y!=b.y)return a.y<b.y;
            return a.id<b.id;
        });
        // Equal destinations identify no deeper section: retain the first source heading.
        m_targets.erase(std::unique(m_targets.begin(),m_targets.end(),[](const Target &a,const Target &b){return a.page==b.page && a.y==b.y;}),m_targets.end());
        m_visible=visibleEntries();indexVisible();
    }
    ++m_revision;endResetModel();if(!alive)return;
    if(priorNotice!=m_notice)emit noticeChanged();
    if(!alive)return;
    updateActive();if(!alive)return;emit revisionChanged();
}
void OutlineSidebarModel::setPosition(int page,double y) {
    if(m_page==page && m_y==y)return;
    m_page=page;m_y=y;updateActive();
}
void OutlineSidebarModel::updateActive() {
    m_active=-1;
    if(m_page>=0 && std::isfinite(m_y)) {
        const Target position{m_page,-1,m_y+2};
        const auto upper=std::upper_bound(m_targets.begin(),m_targets.end(),position,[](const Target &a,const Target &b){return a.page<b.page || (a.page==b.page && a.y<b.y);});
        if(upper!=m_targets.begin())m_active=std::prev(upper)->id;
        else {
            const auto first=std::lower_bound(m_targets.begin(),m_targets.end(),m_page,[](const Target &a,int page){return a.page<page;});
            if(first!=m_targets.end() && first->page==m_page)m_active=first->id;
        }
    }
    selectCurrent();
}
void OutlineSidebarModel::selectCurrent() {
    int selected=m_active;
    while(selected>=0 && rowForEntry(selected)<0)selected=m_nodes[selected].parent;
    if(selected==m_current)return;
    const auto old=m_current;m_current=selected;
    QPointer<OutlineSidebarModel> alive(this);
    for(int id:{old,m_current})if(const auto row=rowForEntry(id);row>=0) {
        emit dataChanged(index(row),index(row),{CurrentSection});if(!alive)return;
    }
    emit currentEntryChanged();
}
bool OutlineSidebarModel::toggle(int id) {
    const int row=rowForEntry(id);if(row<0 || !m_nodes[id].children)return false;
    QPointer<OutlineSidebarModel> alive(this);auto &n=m_nodes[id];n.expanded=!n.expanded;auto next=visibleEntries();
    if(n.expanded) {
        const int count=int(next.size()-m_visible.size());
        if(count>0){beginInsertRows({},row+1,row+count);if(!alive)return false;m_visible=std::move(next);indexVisible();endInsertRows();}
    }else {
        const int count=int(m_visible.size()-next.size());
        if(count>0){beginRemoveRows({},row+1,row+count);if(!alive)return false;m_visible=std::move(next);indexVisible();endRemoveRows();}
    }
    if(!alive)return true;
    emit dataChanged(index(row),index(row),{Expanded});if(alive)selectCurrent();return true;
}
