# How the plugin handles credentials

Notes for a security review (VIDP-489), checked against the code on December 25, 2026.

## What it holds

| Secret | What it can do | Where it is kept |
| --- | --- | --- |
| Application password | Everything its user can do through the site's REST API | macOS: the Keychain. Windows and Linux: memory only, until OBS closes |
| Upload token | Upload to one site | Memory only. A new one is asked for when needed |
| Upload key token | Continue one upload | Memory only. Left out of `queue.json` |

`settings.json` holds the sites' names, addresses, blog ids and user names. `queue.json` holds
the recordings' paths, titles, descriptions, upload addresses and video ids. Neither holds a
secret, and neither is encrypted.

## Rules the code follows

- **Only over HTTPS.** An application password is only sent to an `https://` address. An
  `http://` REST API address that a site advertises, or that is in `settings.json`, is changed
  to `https://`. Exceptions, for development: `localhost`, `*.local` and `*.test`.
- **No redirects with credentials.** Requests with a password or a token don't follow redirects.
  The check of a new site's address does, but it sends no credentials, and the next step shows
  the address that answered.
- **Upload tokens stay with the service.** They are only sent to `public-api.wordpress.com`,
  even if a reply or `queue.json` names another server for the upload.
- **Nothing secret in the log.** The log gets hosts, file names, video ids, HTTP statuses and
  error messages. A user name and password typed as part of an address are dropped at once.
  What a server said is kept on one line, so that it can't look like another log entry.
- **Text from servers is text.** Site names and error messages are never shown as markup.
- **Removing a site deletes its password**, and so does adding it again with another user. The
  password still works until it is deleted on the site as well.

## Open questions for the reviewers

1. An application password gives access to much more than uploads. The WordPress.com sign-in
   would narrow it, once there is an OAuth app for the plugin.
2. Is plain HTTP on `*.local` acceptable? Such an address can be another machine on the same
   network.
3. Is memory-only storage on Windows and Linux fine for a beta, or should the plugin use the
   Credential Manager and the Secret Service first?
4. Memory dumps were not looked at. Passwords and tokens are ordinary strings in memory.

## Not in the plugin yet

The WordPress.com sign-in: the embedded browser and its cookies, the list of allowed pages, and
the local listener for the browser's answer. `core/src/oauth.*` has the parts that need no
interface (a random `state`, its check in constant time, and exact matching of the redirect
address), with tests, but nothing calls them. They need their own review once they are in use,
and so does the request to add PKCE on the WordPress.com side.
