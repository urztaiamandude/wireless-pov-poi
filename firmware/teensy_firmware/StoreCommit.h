/*
 * Atomic replace for a paired-storage file.
 *
 * Write the new bytes beside the current file, move the current file to a
 * backup, then install the new file. A failed install puts the backup back.
 * The current file is never deleted before the replacement is in place, so a
 * failed rename or a power loss leaves the previous image, bank, pattern,
 * sequence, or manifest recoverable.
 *
 * No Arduino types. The Teensy sketch and the host test share this header.
 */

#ifndef STORE_COMMIT_H
#define STORE_COMMIT_H

#include <stdint.h>

enum StoreCommitStep {
  kStoreCommitWriteTmp = 1,
  kStoreCommitMoveCurrentToBak = 2,
  kStoreCommitInstallTmp = 3,
  kStoreCommitRestoreBak = 4,
  kStoreCommitDropBak = 5
};

// The previous file stays recoverable when the new file is not installed.
inline bool storeCommitKeepsPrevious(bool hadCurrent, bool movedToBak,
                                     bool installed, bool restored) {
  if (!hadCurrent || installed) return true;
  return movedToBak && restored;
}

// A missing current file with a backup present is an interrupted commit.
// A finished delete removes both the file and the backup, so this restore
// cannot put a deleted file back.
inline bool storeCommitShouldRestore(bool currentExists, bool bakExists) {
  return !currentExists && bakExists;
}

// A backup beside a file that is already installed is leftover from a
// finished commit. Drop it so a later delete cannot be undone by recovery.
inline bool storeCommitShouldDropBak(bool currentExists, bool bakExists) {
  return currentExists && bakExists;
}

// A delete is finished only when the file and its backup are both gone.
inline bool storeDeleteFinished(bool currentExists, bool bakExists) {
  return !currentExists && !bakExists;
}

// Remove the backup before the live file. Recovery restores a backup only
// when the live file is missing. Removing the live file first leaves that
// state, and a later stat puts the deleted file back.
inline bool storeDeleteRemovesBackupFirst() {
  return true;
}

// After the backup is gone, an interrupted delete still has the live file,
// so recovery does not restore anything.
inline bool storeInterruptedDeleteRestoresFile(bool backupRemoved, bool liveRemoved) {
  return storeCommitShouldRestore(!liveRemoved, !backupRemoved);
}

#endif
