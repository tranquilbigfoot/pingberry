#ifndef ACCOUNTFILES_HPP
#define ACCOUNTFILES_HPP

#include <QList>
#include <QString>

// Where everything that belongs to one account is stored. Accounts are numbered;
// the first one has the names from before there could be several, so that nothing
// had to be moved. Never change what these return for an existing account: its
// encryption keys are in the database.
class AccountFiles
{
public:
    explicit AccountFiles(int number);
    // The account in use
    static AccountFiles current();
    static void setCurrent(int number);
    // Every account, also one that nobody has logged in to yet
    static QList<int> numbers();
    // Those that are logged in
    static QList<int> loggedIn();
    // Returns the number of a new, empty account
    static int add();
    // Deletes everything of this account. It must not be in use.
    void remove() const;

    // Empty if nobody is logged in
    QString userId() const;
    // The Hub's own number for it, 0 if there is none
    qint64 hubAccount() const;
    void setHubAccount(qint64 id) const;
    // The user doesn't want this account in the Hub
    bool hubExcluded() const;
    void setHubExcluded(bool excluded) const;
    // To recognize the account when the Hub opens a chat: this is part of what we
    // give the Hub, and findIn() returns the number, or 0
    QString mark() const;
    static int findIn(const QString &text);

    int number() const { return mNumber; }

    QString database() const;           // messages and encryption keys
    QString mediaCache() const;         // a folder
    QString backgroundPhotos() const;   // a folder
    // Names for QSettings
    QString sessionSettings() const;    // login, recovery key and choices
    QString backgroundSettings() const;

private:
    QString name(const QString &base, const QString &ending = QString()) const;

    int mNumber;
};

#endif
