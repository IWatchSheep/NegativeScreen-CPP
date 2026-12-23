# Restoring the Private Development Checkpoint

The USB checkpoint contains a Git bundle, a complete clone of the committed repository, the accepted `CHATGPT_REVIEW.zip`, review evidence, and this instruction file. Generated build directories and IDE state are intentionally excluded.

1. Verify the SHA-256 values recorded in `BACKUP_MANIFEST.txt` before using the bundle or archive.
2. Clone the repository from the bundle:

   ```powershell
   git bundle verify .\NegativeScreen-CPP.bundle
   git clone --branch main .\NegativeScreen-CPP.bundle .\NegativeScreen-CPP
   ```

3. Copy the saved `CHATGPT_REVIEW.zip` and `review-evidence` directory from the USB checkpoint into the restored repository root.
4. Verify the review archive against the SHA-256 recorded in `DEVELOPMENT_CHECKPOINT.md`.
5. To resume GitHub work, verify the `origin` URL and private visibility first. Authenticate using the approved GitHub credential manager; never store credentials in the repository or backup. Push normally and never force-push.

The bundle is the offline recovery source. The remote must remain private; this checkpoint is not a public release.
