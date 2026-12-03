Windows next-word refresh after a builtin candidate is accepted
==============================================================

Review patch against the frozen joint source archive SHA-256 ca6619bc52486e11948a0ec319ca3f5a58590187506dc946a1ef5eee3d5e751a. Apply source.patch at the matching source root. Before and after hashes of windows/text_service.cpp are 58c75dc589bc631461033824f81813bccaeef36e2cd57ab91fb102f2a30913fe and 71f05c098c0d31060b28a25cc5d557ce9d116efcf8e33da21d94acabb4ec8b2b.

For the focused native regression, use the paired-actions.cpp.fragment entry point in a temporary copy of windows/phrase_association_tsf_test.cpp in place of its main. It reuses the existing mock TSF fixture. Baseline had no request after choosing ER; the repaired path and external edit both produced a request and list, preserved caret 11 and rejected the stale UI. Existing builtin and enhancement suites passed 28 and 7 cases. Real application acceptance pending.
