# Setting up Google Drive, OneDrive and Dropbox

MEGA works as soon as you install Uplink. For the other three, the service wants to know which app is signing you in, so each one needs a small registration. You do it once, it's free, and it takes about five minutes per service. You can do only the ones you want.

You end up with a few IDs. Then either:

- **Type them on the console:** in Uplink open **accounts**, pick the service, press **X**, and type each ID with the on-screen keyboard. They are saved to `/data/uplink/clients.json`. Or
- **Copy a file:** write `/data/uplink/clients.json` on your PC and send it over GoldHEN's FTP server (port 2121). It looks like this, and you can leave out any service you aren't using:

```json
{
  "google.client_id": "1234567890-abc.apps.googleusercontent.com",
  "google.client_secret": "GOCSPX-...",
  "microsoft.client_id": "00000000-0000-0000-0000-000000000000",
  "dropbox.app_key": "abcd1234efgh567",
  "mega.app_key": ""
}
```

Treat `google.client_secret` as private to you, and never put this file in a public repository. The IDs only let people sign in *to your registration*; they don't give anyone access to your files. What does is signing in and approving on your phone.

Keep the registrations to yourself, or at least to people you trust: each one counts towards your own app's limits with the service.

---

## Google Drive

Uplink asks for the `drive.file` permission only: it can see and change files it created itself, and nothing else in your Drive.

1. Go to the [Google Cloud console](https://console.cloud.google.com/) and create a project (any name, for example `Uplink`).
2. In **APIs & Services > Library**, search for **Google Drive API** and press **Enable**.
3. Open **Google Auth Platform** (older consoles call it **OAuth consent screen**) and press **Get started**. App name `Uplink`, your e-mail as the support e-mail, audience **External**, your e-mail again as the contact, accept the policy, **Create**.
4. Under **Data access**, add the scope `.../auth/drive.file` (Google marks it as non-sensitive).
5. Under **Audience**, press **Publish app** so the status is **In production**. Leave it at **Testing** and Google expires the sign-in after 7 days, so you would have to sign in again every week. Because `drive.file` is a non-sensitive scope, Google shouldn't ask you to go through verification just to use it yourself. If it shows an "unverified app" warning when you approve on your phone, that's your own app: press **Advanced** and continue.
6. Under **Clients**, press **Create client**. Application type: **TVs and Limited Input devices**. Name it anything, **Create**.
7. Copy the **Client ID** and the **Client secret**. These are `google.client_id` and `google.client_secret`.

Uploads land in a folder called **PS4 Uplink** in My Drive. **Receive** shows that folder too, but only the files Uplink itself put there: the `drive.file` permission (the only Drive permission Google's code sign-in allows) hides everything else in your Drive, and also anything you drop into that folder by hand.

## OneDrive

Uplink asks for `Files.ReadWrite.AppFolder`, `User.Read` and `offline_access`. That gives it one folder of its own under `Apps` in your OneDrive and nothing else.

1. Sign in to the [Microsoft Entra admin center](https://entra.microsoft.com/) with your Microsoft account and open **Entra ID > App registrations > New registration**. If it says you need a directory, accept the free one it offers.
2. Name: `Uplink` (this becomes the folder name under `Apps`). Supported account types: **Accounts in any organizational directory and personal Microsoft accounts**. Leave the redirect URI empty. **Register**.
3. Open **Authentication** (it may be under **Authentication (Preview)**), find **Allow public client flows** and set it to **Yes**. Save. Without this the code sign-in is refused.
4. Open **API permissions > Add a permission > Microsoft Graph > Delegated permissions** and add `Files.ReadWrite.AppFolder`, `User.Read` and `offline_access` if they aren't there already. None of them needs an administrator's consent.
5. On **Overview**, copy the **Application (client) ID**. That is `microsoft.client_id`. There is no secret.

Uploads land in `Apps/Uplink` in OneDrive (the name you gave the app). **Receive** shows that folder, including files you add to it yourself, and needs nothing more.

## Dropbox

Dropbox doesn't offer an approve-by-code sign-in for apps like this, so Uplink shows a QR code. You open it on your phone, approve, and Dropbox shows a code to type on the console. Uplink uses PKCE, so there is no secret to keep.

1. Open the [Dropbox App Console](https://www.dropbox.com/developers/apps) and press **Create app**.
2. Choose **Scoped access**, then **App folder**. The name has to be unique across Dropbox, so something like `Uplink-yourname`.
3. On the **Permissions** tab tick `files.content.write`, `account_info.read`, `files.metadata.read` and `files.content.read`, then press **Submit**. The last two are only for **Receive** (looking through the folder and copying files back to the console); sending works without them. Dropbox fixes the permissions into each sign-in, so if you signed in before ticking them, open **Accounts**, sign out of Dropbox and sign in again.
4. On the **Settings** tab copy the **App key**. That is `dropbox.app_key`. You don't need the app secret.
5. Leave **Redirect URIs** empty. Leave the app in **Development** status: that's fine for your own account.

Uploads land in `Apps/<your app's name>` in Dropbox, and **Receive** shows that same folder.

---

## If something doesn't work

- **"invalid_client" or "unauthorized_client" on the console:** the ID was copied wrong, or for Google the client type isn't **TVs and Limited Input devices**.
- **Google signs you out after a week:** the app is still in **Testing**. Publish it (step 5 above).
- **Microsoft says the app is not configured for public client flows:** step 3 of OneDrive.
- **Receive says Dropbox "has not allowed reading yet":** the app is missing `files.metadata.read` or `files.content.read` (Dropbox step 3), or you signed in before they were on. Tick them, press **Submit**, then sign out and in again on the **Accounts** screen.
- **Dropbox says the code is wrong:** the code from the page expires after a few minutes. Start the sign-in again.
- Anything else: `/data/uplink/log.txt` on the console says what the service answered. Take out anything personal before you share it.

To remove access later, delete the app in the service's console, or revoke it in your Google, Microsoft or Dropbox security settings, and delete `/data/uplink/accounts.json` on the console.
