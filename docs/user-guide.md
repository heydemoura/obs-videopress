# VideoPress for OBS: user guide

Upload your OBS recordings to VideoPress on your own WordPress site.

## What you need

- OBS Studio 31.1 or later.
- A WordPress site with [Jetpack](https://jetpack.com) connected to WordPress.com and VideoPress turned on.
- A user on that site who can upload media and is connected to WordPress.com in Jetpack.

Sites hosted on WordPress.com need application passwords. Turning them on moves the site to
WordPress.com's managed hosting, and may need a plan upgrade.

## Install

1. Quit OBS.
2. Download the package for your system from the plugin's releases page.
3. Run the installer, or unpack the portable archive and follow its `INSTALL.txt`.
4. Start OBS. If you don't see the VideoPress dock, open it from the **Docks** menu.

## Connect a site

1. Enter your site's address in the dock and choose **Continue**.
2. Choose **Open Application Passwords**. Your site opens in the browser.
3. Create an application password named *OBS* and copy it.
4. Back in OBS, enter your username on that site, paste the password and choose **Connect**.

An application password belongs to one site and is not your login password.

To add more sites, use **+**. Uploads go to the site shown at the top of the dock, and each OBS
profile remembers its own.

To remove a site from OBS, use **−**. To make sure the password can't be used again, also delete
it on your site's Application Passwords page.

## Upload

- **Recordings** appear in the dock when they finish, ticked. Choose **Upload**.
- **Other videos:** choose **Upload a file…** or drop them on the dock. They start right away.
- **Automatically:** tick **Upload new recordings automatically**.

Double-click a recording to change its title, description, site or privacy, before or after the
upload. The site can't change once the upload has started.

You can close OBS during an upload. It continues the next time you open OBS.

### Options

- What happens after a recording: list it, upload it, or nothing.
- The title for new recordings. You can use `{profile}`, `{scene}`, `{date}` and `{time}`.
- Pause uploads while streaming (on by default) or while recording.
- An upload speed limit.

### Keyboard

Press Tab to move through the dock. On a recording, Enter edits its details, Delete removes it
from the list (the file stays), and Shift+F10 opens its menu.

## If something goes wrong

| Message or problem | What to do |
|---|---|
| This WordPress site doesn't have Jetpack connected | Install Jetpack and connect it to WordPress.com. |
| The site rejected these credentials | Use an application password made on this same site, with that site's username. |
| This user can't upload to VideoPress | In Jetpack, connect your user account to WordPress.com. Your role must allow uploading media. |
| The site refused access (HTTP 403) | A security plugin or firewall may block the REST API or application passwords. Allow them for your user. |
| VideoPress is turned off on this site | Turn it on in **Jetpack → Settings → Performance**. |
| Not enough VideoPress storage left | Delete videos you don't need, or upgrade your plan. |
| Larger than the 6 GB upload limit | In OBS, turn on automatic file splitting in **Settings → Output → Recording**, or lower the bitrate. |
| The file changed after it was queued | Choose **Retry** to upload the new version. |
| Uploads paused while streaming | They continue when the stream ends. You can change this in **Options**. |
| Uploaded, but not set to private | The video is on your site with the site's default privacy. Choose **Retry**, or change it on the site. |
| No saved password for this site | On Windows and Linux, passwords are kept until you close OBS. Remove the site and add it again, then choose **Retry**. |

For anything else, look for lines with `[obs-videopress]` in the OBS log, under **Help → Log Files**.

## Privacy

- Your video, title and description go to WordPress.com, which stores them for your site.
- The plugin talks only to your site and to WordPress.com. It has no analytics.
- On macOS, application passwords are kept in the Keychain. On Windows and Linux they stay in
  memory until you close OBS.
- Your sites, options and upload list are saved in the plugin's OBS configuration folder.
- A video you make private in OBS follows your site's default privacy for a moment after the
  upload, until the change is saved. If that matters, make videos private by default on your
  site first.
