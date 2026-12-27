#include "PhoneBook.hpp"

#include <QRegExp>
#include <QSet>
#include <QStringList>
#include <QTime>
#include <QUrl>
#include <bb/cascades/pickers/ContactSelectionMode>
#include <bb/pim/contacts/ContactAttributeBuilder>
#include <bb/pim/contacts/ContactBuilder>
#include <bb/pim/contacts/ContactListFilters>

using namespace bb::cascades::pickers;
using namespace bb::pim::contacts;

PhoneBook::PhoneBook(QObject *parent)
    : QObject(parent)
    , mPicker(0)
{
}

QString PhoneBook::addressIn(const ContactAttribute &attribute)
{
    QString value = attribute.value().trimmed();
    QRegExp address("@[^:\\s/?]+:[^\\s/?]+");
    if (attribute.kind() == AttributeKind::Website) {
        int at = value.indexOf("matrix.to/#/", 0, Qt::CaseInsensitive);
        if (at < 0) return QString();
        value = QUrl::fromPercentEncoding(value.mid(at + 12).section('?', 0, 0).toUtf8());
    } else if (attribute.kind() != AttributeKind::InstantMessaging) {
        return QString();
    }
    return address.exactMatch(value) ? value : QString();
}

void PhoneBook::refresh()
{
    QTime timer;
    timer.start();
    QVariantList people;
    QSet<QString> found;
    QSet<int> seen;
    QList<AttributeKind::Type> kinds;
    kinds << AttributeKind::Website << AttributeKind::InstantMessaging;
    foreach (AttributeKind::Type kind, kinds) {
        ContactListFilters filters;
        filters.setHasAttribute(kind).setIncludeAttributes(kinds).setLimit(0); // 0: all
        foreach (const Contact &contact, mService.contacts(filters)) {
            if (seen.contains(contact.id())) continue;
            seen << contact.id();
            QList<ContactAttribute> attributes = contact.attributes();
            bool complete = false;
            foreach (const ContactAttribute &attribute, attributes)
                if (attribute.kind() == kind) complete = true;
            // Lists may leave parts out
            if (!complete) attributes = mService.contactDetails(contact.id()).attributes();
            foreach (const ContactAttribute &attribute, attributes) {
                QString userId = addressIn(attribute);
                if (userId.isEmpty() || found.contains(userId)) continue;
                found << userId;
                QVariantMap person;
                person["userId"] = userId;
                person["name"]   = contact.displayName();
                QString photo = contact.smallPhotoFilepath();
                person["photo"]  = photo.isEmpty() ? QString("")
                                 : photo.startsWith("file://") ? photo : "file://" + photo;
                people << person;
            }
        }
    }
    if (timer.elapsed() > 300)
        emit message("Timing: read the phone's contacts in " + QString::number(timer.elapsed()) + " ms");
    if (people == mPeople) return;
    mPeople = people;
    emit changed();
}

QString PhoneBook::nameOf(const QString &userId) const
{
    foreach (const QVariant &v, mPeople) {
        const QVariantMap person = v.toMap();
        if (person.value("userId").toString() == userId) return person.value("name").toString();
    }
    return QString("");
}

ContactAttribute PhoneBook::attributeFor(const QString &userId)
{
    ContactAttributeBuilder builder;
    builder.setKind(AttributeKind::Website).setSubKind(AttributeSubKind::Other)
           .setLabel("Matrix").setValue("https://matrix.to/#/" + userId);
    return builder;
}

void PhoneBook::add(const QString &userId, const QString &name)
{
    if (userId.isEmpty()) return;
    ContactAttributeBuilder given;
    given.setKind(AttributeKind::Name).setSubKind(AttributeSubKind::NameGiven)
         .setValue(name.isEmpty() ? userId : name);
    ContactBuilder builder;
    builder.addAttribute(given).addAttribute(attributeFor(userId));
    Contact made = mService.createContact(builder, false);
    if (!made.isValid() || made.id() <= 0) {
        emit failed(tr("The contact could not be saved. The phone may not allow this app to use its contacts."));
        return;
    }
    refresh();
    emit saved(made.displayName());
}

void PhoneBook::chooseFor(const QString &userId)
{
    mChoosingFor = userId;
    if (!mPicker) {
        mPicker = new ContactPicker(this);
        mPicker->setMode(ContactSelectionMode::Single);
        mPicker->setTitle(tr("Add to"));
        connect(mPicker, SIGNAL(contactSelected(int)), this, SLOT(onChosen(int)));
    }
    mPicker->open();
}

void PhoneBook::onChosen(int contactId)
{
    QString userId = mChoosingFor;
    if (userId.isEmpty()) return;
    Contact contact = mService.contactDetails(contactId);
    if (!contact.isValid()) {
        emit failed(tr("This contact could not be read."));
        return;
    }
    if (contact.isReadOnly()) {
        emit failed(tr("This contact can't be changed."));
        return;
    }
    foreach (const ContactAttribute &attribute, contact.attributes()) {
        if (addressIn(attribute) != userId) continue;
        emit saved(contact.displayName());
        return;
    }
    Contact updated = mService.updateContact(contact.edit().addAttribute(attributeFor(userId)));
    if (!updated.isValid()) {
        emit failed(tr("The contact could not be changed."));
        return;
    }
    refresh();
    emit saved(contact.displayName());
}
