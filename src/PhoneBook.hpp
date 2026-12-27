#ifndef PHONEBOOK_HPP
#define PHONEBOOK_HPP

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <bb/cascades/pickers/ContactPicker>
#include <bb/pim/contacts/Contact>
#include <bb/pim/contacts/ContactAttribute>
#include <bb/pim/contacts/ContactService>

// The phone's own contacts, as far as they have a Matrix address. It is kept as a website,
// like https://matrix.to/#/@anna:example.org, which every phone and computer can show.
// Nothing from the phone's contacts is sent anywhere.
class PhoneBook : public QObject
{
    Q_OBJECT

public:
    explicit PhoneBook(QObject *parent = 0);

    // Read them again. Emits changed() if there is something new.
    Q_INVOKABLE void refresh();
    // Those with an address: userId, name and photo, a file:// address or empty
    Q_INVOKABLE QVariantList people() const { return mPeople; }
    // What the phone calls someone, or empty
    Q_INVOKABLE QString nameOf(const QString &userId) const;
    // Save an address in a new contact, or in one that the user picks from a list. Emit
    // saved() or failed().
    Q_INVOKABLE void add(const QString &userId, const QString &name);
    Q_INVOKABLE void chooseFor(const QString &userId);

signals:
    void changed();
    void saved(const QString &name);
    void failed(const QString &message);
    void message(const QString &text); // for the debug log

private slots:
    void onChosen(int contactId);

private:
    // The Matrix address in it, or empty
    static QString addressIn(const bb::pim::contacts::ContactAttribute &attribute);
    static bb::pim::contacts::ContactAttribute attributeFor(const QString &userId);

    bb::pim::contacts::ContactService mService;
    QVariantList mPeople;
    bb::cascades::pickers::ContactPicker *mPicker;  // QML doesn't know this type
    QString mChoosingFor;
};

#endif
