# Bug reports

The launcher's **Bug Report** page lets a player send a problem report, and the
companion Worker (`server/crackdown-bug-reports`) stores it and serves a private
administrative dashboard. The system is independent of Online Play: nothing is
contacted until the player sends a report, and no game account is involved.

## Player workflow

1. **Problem description.** The player types what went wrong (10–500 characters).
2. **Log selection.** The page lists the newest session and crash logs. The full
   unknown-build diagnostic block (Lote 13) is preferred over the ordinary log
   tail, so a large structured diagnostic is sent in full (up to 64 KiB of log
   text; a longer log is clipped and marked as clipped).
3. **Submission preview.** The page shows exactly what will be sent — the same
   fields, in the same order, that the request body carries. The private receipt
   is never part of the preview.
4. **Crash dump (optional).** If a dump beside the selected log passes validation
   (same session stem, a real `MDMP` minidump, 32 bytes–8 MiB) the player can
   tick **Attach crash report**. This is explicit consent; a dump is never
   attached automatically. Only the file name and size appear in the preview.
5. **Send.** The launcher POSTs the report. On success it shows the **Report ID**
   and, once, the **private receipt**, and stores the report in the local history.
   On failure the description, selected log and attachment choice are kept so the
   player can try again without retyping.

## Private receipts

Every sent report has a random 256-bit receipt (64 lowercase hex characters).
The receipt proves ownership of that one report. Only a salted hash of it is
stored on the Worker, so the service cannot reveal a receipt it was not given.
The receipt is shown once, is never written to the preview, the logs or the
command line, and must be kept private by the player.

## Safe retries (no duplicates)

The launcher names its own idempotency key and receipt when a send begins and
stores them with a `sending` report before the request goes out. If the Worker
accepts the report but the response is lost, the player can **Retry send** (even
after a launcher restart): the same key returns the original report ID and
receipt with `duplicate: true` instead of filing a second one. Only salted hashes
of the key and receipt are stored, and a resend whose receipt does not match the
original is refused, so authorization is unchanged.

## Local report history

Sent reports are kept in `bug_reports.json` under the launcher's user folder
(next to saves and settings). Writes are atomic (`.new` then rename); a damaged
file is set aside as `.damaged` and never overwritten in place. The history is
capped at the 50 most recent reports. No administrative token is ever stored
there.

## My reports

* **Background refresh** checks the newest status of every tracked report.
* **Developer messages** and status changes are shown; an unseen message raises a
  **New reply** banner and a sidebar notification dot, and is prioritised over a
  plain status change.
* **Awaiting player test.** When a report is `awaiting_player_test` the player can
  answer **Yes, fixed** or **No, still happening**. The first answer is final; a
  repeated answer is accepted as a no-op, a different answer is refused as
  `already_answered`, and an answer to a superseded request is refused as
  `stale_request`. A player confirming a fix never changes the administrative
  status to Fixed automatically.
* **What was sent** re-reads the stored report from the service for its owner.
* **Remove from this PC** forgets a report locally only; it never deletes it on
  the server.

## Crash dump uploads

A dump is uploaded in 64 KiB base64 chunks after the report exists:

* `POST /v1/reports/dump` starts or resumes and returns the stored offset, the
  announced total and whether it is already complete.
* `POST /v1/reports/dump/chunk` appends one chunk at the current offset; a
  repeated offset is accepted as a duplicate, so a retry never doubles data.
* `POST /v1/reports/dump/end` finalises only when the announced bytes arrived and
  the first bytes are a minidump.

Because the start offset is read from the service, an interrupted upload resumes
after a launcher restart, and retrying never creates a second report. A dump is
downloadable only through the authenticated dashboard, never through the player
report APIs.

## Administrative dashboard

`/admin` is a static page backed by `/admin/api/*`. It requires
`CRACKDOWN_BUG_REPORT_ADMIN_TOKEN` (a Cloudflare secret, at least 24 characters)
sent as a Bearer header. It provides status and feedback filters, a new-report
counter, report/log/dump download, status changes, test-request revisions and
deletion. Responses are `no-store`, the page is served with a strict CSP and
`X-Frame-Options: DENY`, and cross-origin API calls are refused. Failed sign-ins
are rate-limited (burst 10, then one per 30 s per address).

## Identity and storage isolation

The Worker is `crackdown-bug-reports`, with its own Durable Object class
(`BugReportDesk`, SQLite) and its own rate-limit namespace. It never reuses
another game's namespace, credentials or storage.

## Rate limits (actual values)

* Report submissions: 3 per address per hour, 10 per address per day, 300 per day
  overall.
* Edge rate-limit binding `REPORT_LIMITER`: 20 requests / 60 s per address.
* Admin sign-in failures: burst 10, then 1 per 30 s per address.

## Retention (actual values)

* Reports kept: 500. Status/tracking rows kept: 5000.
* Dumps kept: 100. An unfinished upload expires after 24 hours.
* Log text: 64 KiB. Description: 10–500 characters. Dump: 32 bytes–8 MiB.

## Database compatibility

Schema changes are additive and idempotent: new columns are added with
`ALTER TABLE` only when missing, so an older database upgrades in place and older
reports (without receipts, title/media/runtime) keep working.

## Worker configuration and manual provisioning

The Worker configuration lives in `server/crackdown-bug-reports/wrangler.toml`.
You must perform these steps manually, once:

1. **Rate-limit namespace.** In the Cloudflare dashboard create a rate-limiting
   namespace for this Worker and write its id into `wrangler.toml` as
   `namespace_id` (a string). The committed value `"0"` is a placeholder;
   `tools/worker.ps1` refuses a real deploy while it is still `"0"`.
2. **Admin secret.** Set the dashboard token (value never committed):
   `npx wrangler secret put CRACKDOWN_BUG_REPORT_ADMIN_TOKEN`
   (run inside `server/crackdown-bug-reports`).
3. **Deploy** (only when you intend to):
   `.\tools\worker.ps1`
4. **Built-in endpoint.** `kDefaultBugReportEndpoint` in `src/launcher_bug_report_client.h` is configured to `https://crackdown-bug-reports.saulobenigno.workers.dev`.
For development, `CRACKDOWN_BUG_REPORT_URL` overrides the optional `crackdown_bug_report_url` launcher setting and the built-in default.
Local HTTP is accepted only for the loopback development server.

Required Cloudflare resources: a Worker with `workers_dev`, one SQLite-backed
Durable Object class `BugReportDesk`, and one rate-limit namespace. Required
secret name (no value here): `CRACKDOWN_BUG_REPORT_ADMIN_TOKEN`.

## Local tests and DryRun

* Native client logic: `.\tools\test.ps1 -Lote14 -Jobs 1`
* Worker suite (headless, no network): `node --test` inside
  `server/crackdown-bug-reports`, or `.\tools\test.ps1 -Group worker -Jobs 1`
* Bundle check (uploads nothing): `.\tools\worker.ps1 -DryRun`

## Platform limitations

* **Windows** uses WinHTTP (system proxy and certificate store, TLS by Windows).
* **Linux** uses the system `curl` (installed with the OS or your package
  manager); reports cannot be sent without it. Certificate validation is always
  on, redirects are never followed, and response bodies are bounded.