# Linux frontend architecture

The SDL frontend deliberately keeps platform-independent behavior outside `main.cpp`. New logic
should normally be added to one of these focused modules and covered by the matching suite in
`tests/test_*.cpp`, registered through `tests/test_harness.h`:

- `file_list`: discovery, ordering, navigation modes, direct sibling-folder jumps, configurable
  folder-boundary wrap-around, current-file preservation, and the transient marked-image toggle pair
  used for A/B comparison. The marked path's index in the active ordered list is cached for
  constant-time thumbnail rendering. `IndexOf(path)` uses the same sorted path index for an exact
  optional result; unlike the internal selection lookup, a missing path never falls back to the last
  entry. Each entry also owns an immutable `SourceDescriptor` captured with its filesystem metadata
  during enumeration. `MutationRevision()` changes when membership or ordering changes, while
  `DescriptorRevision()` changes when source identity or metadata is refreshed; ordinary current-image
  navigation changes neither. Filename sort data is folded once per entry and the natural comparator
  consumes that cached key, retaining existing numeric, case, leading-zero, and path-tie behavior.
  Directory discovery remains extension-filtered. During explicit input classification only, a regular
  file with an unsupported suffix may be admitted when a bounded content probe recognizes it as an
  image; that selected file is added alongside the ordinary supported siblings.
  Ordinary-file identity, size, modification time, and optional birth time are requested together with
  `statx`; when that request is unavailable or omits required fields, the stat fallback preserves
  modification-time creation ordering.
- `file_list_scan_worker`: one lazy, low-priority worker for viewer-list initialization, reloads,
  recursive/sibling transitions, dropped inputs, cross-folder marked-image toggles, and
  multiple-input scope changes. Requests carry
  immutable input/settings snapshots with list and descriptor revisions; the worker owns
  enumeration, archive catalog reads, file metadata, sorting, and replacement-list construction. It
  also applies the captured file-list scan options: hidden filtering checks a dot-prefixed image
  basename for both filesystem files and archive members, and the optional minimum size filters
  filesystem files by their captured metadata and archive members by uncompressed size. The explicitly
  selected image is retained after filtering, including in multiple-input lists. If selection moves
  while a filter reload is in flight and the new image is absent from that scan, the viewer retries
  against the current selection. Changing either option schedules a revision-checked reload even for
  an empty list with a retained scan scope and drops folder history prepared under the previous filter
  policy. A successful scan moves discarded forward and backward folder histories into its prepared
  result. Sibling jumps, marked-folder jumps, scope changes, and filter reloads therefore release
  obsolete catalog storage on the sort worker. Linux `.hidden` metadata is not consulted.
  The scan worker checks a generation cancellation predicate while traversing and publishes only
  the newest complete result. The SDL thread applies it only after checking generation, membership/order revision,
  descriptor revision, and navigation source. A source refresh invalidates in-flight prepared scans even when
  the active sort order and list membership stay unchanged; dropped-input replacement uses the same
  acceptance check and retries its original request after a stale result.
  While foreground image or spread work is pending, enumeration pauses at the existing continuation
  checkpoints and resumes the same scan when foreground work clears; the active list is never rebuilt or
  replaced early. A foreground yield reported from a nested archive callback is retained by the scan
  owner even if the coordinator gate clears before the scan returns. The worker releases archive
  admissions before waiting for the shared foreground gate; replacement, clear, and shutdown wake
  that wait. Initial input classification (including archive-container, directory, and regular-file
  probes) also uses cancellable source admission, then releases it before catalog reads or paired
  descriptor capture.
  The active `FileList` remains main-thread-owned, so ordinary next/previous steps within its loaded
  entries stay lock-free and do not copy the list. A compact path-sorted vector of entry indices
  preserves logarithmic path selection regardless of the active metadata sort, without duplicating
  each path string. A direct image launch uses a provisional one-image list so decoding can start
  before its folder scan completes. Cancellation never blocks waiting for the worker; destruction
  joins it during normal owner teardown.
- `file_list_sort_worker`: a separate foreground CPU-admitted worker for reordering an already loaded
  catalog. `FileList` shares its immutable entry storage with the request; the worker copies and sorts
  off-thread, then publishes a complete order and path index. The active order stays usable until the
  matching result applies. Application checks catalog and descriptor revisions, then restores the
  source selected at apply time and the marked source by logical path. A descriptor refresh that
  changes the active metadata sort key uses this same asynchronous path. Superseded results and
  replaced catalog vectors move to worker retirement so their large path and metadata buffers are not
  freed during renderer-thread work.
- `source_work_coordinator` and `work_context`: shared admission across otherwise independent
  worker pools. Foreground source work has a separate lane; speculative and metadata reads share one
  active lane and new background source admission waits while foreground work is pending. A partner
  in the currently displayed spread uses foreground admission even when its cache request originated
  as background work. Admission identity is separate from cache/source-version identity: valid
  descriptors match by backing device and inode, while size and modification time remain part of
  source freshness and cache keys. If either side lacks a valid identity, admission falls back to the
  lexically normalized absolute backing path; two known, different device/inode pairs remain distinct
  even if a stale path matches. Context construction and admission-key resolution do not stat sources
  before admission, and archive members serialize on their container even when decoders use temporary
  extracted paths. Ordinary-file
  validation holds a cancellable source-only lease; archive validation holds the source/CPU pair across
  both the container stat and member metadata lookup. Scoped admission flags let nested metadata calls
  reuse that pair. One shared CPU semaphore caps
  active processing across pools at the hardware-aware limit (no more than four). RAII leases release
  source and CPU permits on every return, exception, and cancellation. Work needing both resources is
  admitted atomically, so a source lane is never held while waiting for a CPU permit; already-admitted
  contexts must carry both leases together. Waiting work can report live foreground promotion, which
  moves its source and CPU queue positions without holding coordinator locks during owner callbacks.
  Continuation and priority callbacks run outside coordinator locks; nested decoder/helper calls reuse
  the scoped context rather than admitting the same source twice. Archive/catalog cancellation
  callbacks return immediately when foreground work arrives, allowing paired source and CPU leases to
  unwind before the outer worker waits; interrupted workers discard partial results and retry after
  the foreground gate clears. Other metadata workers yield at entries or bounded batches, and canceled
  waiters remove themselves promptly from admission queues. Work carries the observed interruption
  reason across gate changes, so an interrupted traversal retries even if foreground work completes
  before its post-scan check; shutdown wakes coordinator waits.
- `double_page_model`: portrait-pair eligibility, cover handling, aspect-preserving shared-height
  spread geometry, whole-spread quarter-turn placement, page-step navigation, and configurable
  physical-key direction in manga reading order. It owns no image pixels, filesystem work, or SDL
  resources.
- `image_session_controller`: the selected source ticket, monotonically advancing load generation,
  document revision, processing snapshot, and viewport restoration choice. It owns the existing
  `RecentImageLoadState` and temporary clipboard-return viewport while keeping the last committed
  Recents owner distinct from a pending selection. Its selected-load stages cover asynchronous
  JPEG-header or full-source decode, display preparation, renderer-ready upload, commit, and failure.
  A selected-decode mailbox accepts only the active source key and load generation, including
  A-to-B-to-A reversals. Snapshot decisions suppress duplicate decoded work while an exact display
  frame, spread deferral, or header request owns preparation. Viewer commits selected history only
  after the matching prepared frame becomes a renderer texture; failure leaves the previous committed
  history owner intact. It returns value effects for clearing the prior presentation, restoring the
  captured viewport, and preparing the selected source; Viewer applies those effects through its SDL
  and cache adapters. Viewer retains at most one outgoing presentation (one image or both spread
  pages), with its prepared screen rectangles, until the replacement is drawable. Borrowed cache
  textures remain explicitly pinned through protection updates, eviction, and active-working cleanup;
  standalone texture ownership transfers to this renderer-thread fallback. Retention copies no pixels
  and keeps the existing shared reservations. Pending selections and reversals keep the same outgoing
  presentation; when a replacement is ready, standalone ownership moves into the existing bounded
  renderer-retirement queue and is destroyed after the replacement frame is presented. Its working
  reservation stays charged until SDL destruction returns. Selected-load failure and teardown keep
  their explicit cleanup paths. Slideshow transitions borrow the same outgoing
  presentation when needed;
  canceling an owned transition transfers its standalone texture to the retained presentation.
- `display_preparation_controller` and `display_prefetch_planner`: the display-prefetch planner
  lifetime, viewport and request-batch generations, nearest, secondary, and distant planning phases,
  and a bounded channel of owned `DisplayImageRequest` completions. The nearest phase submits only the
  direction-preferred immediate candidate. Its thread-safe continuation waits until that representation
  is reusable or reaches a terminal failure or skip outcome, including speculative admission rejection,
  then admits the opposite immediate neighbor, and only then distant JPEG/SVG metadata reads and generic
  raster decodes. Decoded-cache pressure reports a terminal skip for a canceled immediate neighbor
  while discarding farther work, and duplicate renderer uploads do not resolve the surviving logical
  request. Planning uses the configured retained-cache capacity; priority-aware cache admission handles
  eviction when lower-priority entries occupy that capacity. Cancellation drops saved later phases.
  Worker callbacks retain the owned batch snapshot and continuation state, never a raw viewer or
  display-cache pointer. Viewer drains the channel on the event thread and submits requests to
  `DisplayImageCache`; explicit shutdown closes the channel and joins the planner before renderer and
  cache teardown.
- `presentation_controller`: presentation and held-navigation readiness layered over
  `DoublePagePresentationModel`. It evaluates one `PresentationReadinessSnapshot` into separate
  decisions for drawing the committed image, releasing its retained fallback, drawing a complete
  spread, and repeating navigation. The snapshot keeps same-path committed pixels distinct from a
  provisional selection, and source-dimension waits distinct from selected-load waits: the former
  may keep the current image drawable while delaying fallback release, while the latter blocks held
  navigation. A ready spread may replace the fallback before its first presentation, but held
  navigation waits for the renderer's acknowledgement after `SDL_RenderPresent` returns. The
  controller also plans single-page fallback, dimension waits, rotated spread geometry, and
  pair-request admission from value snapshots. Its animation-frame transition model keeps the
  committed frame identity separate from one provisional target, accepts readiness only for the
  matching source, owner generation, document revision, target generation, and display request key,
  and commits or fails that target without owning pixels or SDL resources.
- `archive_source` and its internal modules: `archive_source.cpp` owns the public generic
  container/member API, source identity, session-password lifecycle, and bounded temporary-member
  extraction. `archive_source_catalog.cpp` owns catalog-cache/coalescing policy, while
  `archive_source_readers.cpp` owns ZIP/libarchive traversal and the optional 7-Zip/RAR reader
  boundaries. The private `archive_source_internal.h` shares catalog and location records without
  exposing format-specific readers to navigation or preview consumers. Temporary extracted members
  remain owned by `PrivateMemberFile`, whose destructor removes the link and closes the descriptor.
  ZIP and CBZ containers share the central-directory reader and member
  access path; CBZ retains its own display label. 7z and CB7 containers share libarchive's seekable
  reader and member path; CB7 retains its own display label. TAR/TGZ catalogs stream header metadata.
  Encrypted 7z and CB7 use the focused `seven_zip_backend` adapter described below. Ordinary
  unencrypted RAR catalogs and extraction remain on libarchive; when present, the optional
  `rar_backend` probes RAR metadata and handles encrypted RAR4/RAR5 catalogs and extraction.
  Immutable catalogs for at most four containers
  are keyed by device/inode/size/mtime and retain no extracted image payloads. Workers use independent
  libzip/libarchive handles, validate the selected member's identity, and stream at most 128 MiB of
  uncompressed data into an anonymous memory file for existing path-based decoders. Unsafe paths,
  archive links/devices are omitted; encrypted ZIP, data-encrypted 7z, and data-encrypted RAR retain
  their names and locked state. Header-encrypted 7z/RAR return a password-needed catalog result
  without exposing hidden names.
  Catalogs over 100,000 entries are rejected.
  `SourceIdentity` records backing-file device, inode, size, and stat modification seconds/nanoseconds;
  `SourceKey` adds the raw logical path bytes, keeping archive members distinct while sharing their
  container identity. `SourceDescriptor` carries available sort and display metadata as well. Archive
  member size is the uncompressed size. Modification and creation metadata for regular files and
  archive members use Unix epoch nanoseconds; only adapters to `file_time_type` convert to the
  filesystem clock domain. The backing identity retains Unix stat seconds and nanoseconds. Failed
  stats produce an invalid identity that is distinct from every valid cache key.
  New archive formats should extend this backend dispatch while keeping viewer consumers
  on the generic source operations. Catalog/listing and member-extraction tasks acquire the shared
  source lane using the backing container identity. Extraction carries its original archive member
  context into temporary-file decoding, so nested codec calls do not admit the temp path as a new
  source or lose cancellation for the archive read. The extension policy for navigable archive
  containers is separate from the policy for containers accepted by internal member resolution;
  embedded document formats can therefore expose one bounded preview without appearing as folders
  in navigation or the open dialog. Krita `.kra` uses this path to extract only the root
  `mergedimage.png` as one flattened image; it is not exposed as a browsable archive, and the normal
  128 MiB member bound and canonical path validation still apply.
- `seven_zip_backend.h` and its selected implementation: the optional `seven_zip_backend_7zip.cpp`
  wraps the official 7-Zip 24.09 `Format7zF` shared library through `IInArchive`, `IInStream`, and
  per-operation callbacks. A private handler and archive stream are created for each catalog or
  extraction operation; callbacks carry cancellation/generation checks, open/data password requests,
  and bounded member output. Passwords are never placed in argv or sent to a child process. The
  adapter emits raw member paths/metadata and writes extraction chunks into `archive_source`'s
  existing private memory-file flow, where canonical archive path checks and the 100,000-entry/
  128 MiB limits still apply. Without `SEVENZIP_SOURCE_ROOT`, Make selects
  `seven_zip_backend_unavailable.cpp`: unencrypted 7z remains available through libarchive, while
  encrypted 7z reports an explicit unsupported-encryption result.
- `rar_backend.h` and its selected implementation: `rar_backend_ffi.cpp` loads the separately
  packaged `librar_backend.so` through a narrow C ABI with opaque handles, fixed-width fields,
  explicit status codes, and bounded callbacks; `rar_backend_unavailable.cpp` preserves an explicit
  encrypted-RAR fallback for ordinary local builds. The Rust wrapper is pinned to Rust 1.89.0 and
  Apache-2.0 `bitplane/rars` at exact revision `afc60e4c669ba1fe6a18748b16b08164e69c5e44`.
  Cancellation, member-count/header limits, password copying/zeroization, and streaming output
  bounds are enforced across the ABI. Passwords are never passed through argv or a subprocess.
  The RAR cancellation monitor parks between polls. Completion unparks and joins it before the
  borrowed callback context expires, including when completion races the start of the wait.
- `image`: validated mutable BGRA storage, half-open crop extraction, rotate/mirror transforms,
  high-quality downsampling, Catmull–Rom bicubic enlargement, and the automatic/manual picture-level
  processing pipeline.
- `image_transform_geometry`: validated pixel-center mappings and output bounds for free rotation
  and perspective correction, including expanded canvas geometry, centered contained cropping,
  optional source-aspect preservation, and exact orthogonal-turn identification. Perspective uses
  a projective inverse map with bounded edge convergence. Aspect-preserving crops remain centered
  and constrain both edges independently, including unequal adjustments; a cropped axis reduced to
  one pixel samples its center. It performs no pixel allocation or rendering.
- `image_transform_pixels`: cancellable BGRA resampling through validated image-transform geometry,
  with exact pixel copies for orthogonal turns, an unchanged incremental affine path, and incremental
  projective mapping that rejects singular two-dimensional mappings and denominator poles across
  the output canvas.
  Previews use bilinear sampling; final output uses bicubic sampling, transparent uncovered areas,
  and premultiplied-alpha interpolation. Collapsed one-pixel output axes sample their center line;
  both affine source coordinates advance across columns even when the output has only one row.
- `free_rotation_model`: dialog session state and parameter revisions for free-rotation editing.
  Preview results match both the open session and its current parameter revision, while the last
  completed preview remains displayable for that session during later work. Slider drags cancel stale
  preview work and defer a new request until release. Applying freezes edits and rejects preview
  completions until failure resumes editing or the document commit closes the session. Viewer opens it
  from the full context menu and routes input through the modal event phase. Preview textures are
  created and destroyed on the renderer thread; a matching final worker result replaces the document
  only after its renderer texture uploads successfully. Cancel and a zero-degree apply leave the
  document revision unchanged. Selecting or reloading a source closes its previous editor session and
  releases modal playback suppression before replacing the owner.
- `perspective_correction_model`: bounded edge-adjustment, crop/aspect and grid state for the
  perspective-correction dialog, including session and preview revisions. Apply freezes edits and
  rejects stale previews until failure resumes the editor or a successful document commit closes it.
  Slider drags cancel pending preview work and queue one replacement at release; while a newer preview
  is prepared, the last successfully uploaded texture remains visible for the current dialog session.
  Viewer opens it from the full context menu, routes its input through the modal event phase, and owns
  its renderer-thread preview texture/reservation. A replacement texture and reservation replace the
  old pair only after admission and upload succeed. Its preview pauses animation without advancing
  frame-readiness state; every close, source replacement, and successful Apply releases that pause.
  Pixel work remains in the image operation worker, and a matching full-resolution result replaces the
  document only after the new texture uploads successfully.
- `perspective_dialog_layout`: pure window-relative placement for the perspective editor. It switches
  to a compact control arrangement in short windows, keeping mouse targets inside the client area;
  Viewer recomputes the layout after window resizing. Dense layouts reserve separate option and action
  rows, while the renderer fits slider labels and knobs between adjacent tracks.
- `image_document`: lazy current-image metadata plus immutable, shared source and presentation pixels,
  owner/source identity, document revision, frame identity, effective processing snapshots, edit state,
  and transfer of replaced pixel ownership to retirement. No-op processing aliases the source buffer
  instead of copying a second full-resolution image.
- `image_operation_worker`: cancellable CPU-admitted discrete/free rotation, perspective correction,
  crop, resize, materialize, reprocess, selection-copy, and output-size preparation requests. Free-
  rotation and perspective previews return images bounded to 2048 pixels per side and 4 MP without
  changing the document. Shared transform-preview and final-transform helpers apply one geometry to
  source and presentation pixels, retain the effective processing snapshot, and account for output
  allocations before resampling begins. Perspective preview bases retain at least two source pixels
  per axis through initial scaling and later output-bound reductions, as required by their geometry;
  the output crop can still collapse to one pixel. Perspective operations use projective geometry and
  the same alpha-aware resampler as final rotations. Only a matching successful revision can be applied.
  Viewer creates any replacement SDL texture before swapping document pixels, so failure or staleness
  preserves the last successful presentation. Large result and decoded-buffer references retire off
  the event thread.
- `crop_selection_model`: source-image crop bounds, free/aspect/fixed-size selection geometry,
  move/resize hit testing, image/view coordinate conversion, crop-mode drag eligibility, new
  selection release-action planning, and EXIF-aware mapping from displayed crop rectangles to raw
  JPEG coordinates before MCU-boundary alignment; pixel-buffer cropping remains in `image`.
- `crop_size_dialog_model`: fixed-crop dimension text, focus/unit transitions, and validation.
- `go_to_image_number_model`: one-based input validation for selecting an entry in the active
  ordered file list; it leaves list ownership and the subsequent image load to the Viewer.
- `pixel_color_sampler`: bounds-checked BGRA document-source sampling, RGBA hex formatting, and the
  renderer-independent readout cache/pin/copy state. The `pixel_color_sampler_enabled` preference
  defaults to false and is toggled from the context menu; while disabled, Viewer clears the readout,
  retires sampler-owned pixels, and admits no optional source decode. Materialized source pixels
  include geometry edits such as rotate and crop, but exclude non-destructive levels processing; a
  lazy document uses its active decoded frame. If a fitted JPEG has only reduced display pixels, the
  Viewer starts an optional full-source decode only after pointer motion over the committed image.
  Button presses update the sampler gate immediately; admission and completion also check SDL's
  current button mask so stationary held buttons cannot admit optional decoding through stale
  motion state.
  This decode uses focused-preview priority, keeping selected presentation and spread work ahead of
  this optional detail. It observes the shared decoded-image cache through a separate generation-checked channel,
  so the sampler neither replaces selected-load completion nor lowers existing decode priority or
  changes image readiness or playback state. Neighbor-prefetch refreshes retain a focused observer
  only while its source key remains selected. Leaving the image, opening a modal, or changing owners
  rejects stale sampler results and retires unneeded pixel aliases off the event thread. The Viewer
  maps pointer coordinates and updates the sampler during the
  event-thread update phase; the renderer consumes its prepared paint plan without changing sampler
  state. It does not read back the renderer or retain another display-sized buffer.
- `image_processing` and `image_processing_store`: bounded adjustment ranges, parameter identity,
  pixel processing, the atomic native per-image levels database, and its backup/restore. The database
  reader consumes each quoted path before reading its numeric fields so embedded newlines remain
  part of the path. The focused `processing_recipe` module serializes one named adjustment preset
  per versioned JSON file. Recipes are validated before application and remain separate from
  per-image path keys and database restore.
  Recipe file reads and writes run through `FileOperationService`; completions carry recipe values to
  the event thread. Imports open the input in nonblocking mode and verify the opened descriptor
  refers to a regular file so a FIFO cannot block worker shutdown. Recipe dialogs pause playback,
  export their captured preset, and bind imports to
  the selected path, source key, and image-session generation that opened the dialog.
- `image_decoder`, `image_writer`, and `image_formats`: codec boundaries and format policy.
  `image_formats` owns both the extension policy used by listings and bounded content-signature
  detection used by decoding. The decoder selects a recognized content format before falling back to
  suffix dispatch; ambiguous or unknown signatures retain the existing suffix path. Unknown-suffix
  probing occurs only for explicitly opened paths, never for every entry in a folder scan. PNG probing
  follows bounded chunk headers to distinguish APNG from static PNG, and accepts a cancellation
  predicate. Ambiguous TIFF signatures preserve the RAW reader for known camera suffixes so a
  preview IFD cannot replace sensor development. Recognized content takes precedence over the `.kra`
  flattened-preview fallback, which remains selected for actual project containers.
  `image_decoder.cpp` owns validation, append/conversion helpers, source admission, and codec dispatch;
  `image_decoder_stb.cpp`, `image_decoder_jpeg.cpp`, `image_decoder_apng.cpp`,
  `image_decoder_builtin.cpp`, `image_decoder_optional.cpp`, and `image_decoder_svg.cpp` isolate the corresponding reader
  families behind the shared internal interface. The PSD reader validates complete planar payloads
  before allocating pixels, decodes channel rows directly into the final BGRA buffer rather than
  keeping a full image plane per channel, and checks cancellation during file reads and row work.
  Every codec passes its request `WorkContext` through the required BGRA/RGBA append arguments, so
  output-channel conversion and alpha inspection can stop with the owning request.
  Each decoder keeps an `AnimationFrameBudget` while appending frames, charging bytes only after
  successful publication rather than rescanning the preceding frames. Shared append paths enforce
  the 512 MiB pixel budget and 16,384-frame ceiling; APNG rejects excessive declared or actual frame
  controls during chunk parsing before retaining their frame metadata. APNG source-over blending
  normalizes straight-alpha colors using the full source and destination weights, then rounds the
  stored output channels and alpha to bytes.
  `exif_orientation` owns the validated BGRA pixel
  transform for EXIF orientations 1-8. JPEG decoding reads orientation from saved APP1 markers and
  reports oriented dimensions in header and reduced-DCT paths and exposes stored dimensions,
  orientation, and raw MCU geometry for lossless crops; PNG/APNG and WebP apply the same
  transform after decoding, while TIFF resets libtiff to stored raster order before applying it.
  TIFF's RGBA conversion also unpremultiplies its raster into the viewer's straight-alpha BGRA
  convention. This keeps source geometry and displayed pixels aligned, including the four
  axis-swapping cases.
  `image_writer.cpp` owns validation and dispatch;
  `image_writer_jpeg_png.cpp`, `image_writer_basic.cpp`, and `image_writer_optional.cpp` hold codec
  implementations. Writers using C++ output streams explicitly close them and check the resulting
  stream state before returning success, so a buffered write failure cannot permit save publication.
  Decoder-owned pixel buffers move into `DecodedImage` when the decoder has finished
  using them. JPEG uses a scoped stdio source so external in-place truncation returns a libjpeg input
  error rather than faulting a file mapping with SIGBUS. Non-longjmp codec handles use scope
  ownership; libjpeg/libpng retain explicit cleanup at their `setjmp` recovery points because those C APIs report failures with
  `longjmp`; creation flags read after recovery are volatile so an encoder failure still releases
  its native handle. Image decoders resolve archive-member paths through `archive_source` before
  invoking the existing codec path, retaining ordinary-file and reduced-DCT JPEG behavior. Krita
  `.kra` decoding resolves the root `mergedimage.png` through the same bounded archive-member API.
  Content dispatch runs inside existing admitted asynchronous source preparation. The reduced-DCT
  display path retains its direct JPEG attempt and only invokes content detection when that attempt
  fails; generic decodes use content signatures first. Unknown and ambiguous formats fall back to
  the existing extension-based dispatch. SVG/SVGZ use optional librsvg 2.46+ and Cairo support; a
  local build without those packages retains format recognition but publishes an explicit
  unavailable-codec error. `image_decoder_svg.cpp` bounds encoded and inflated input, accepts one
  gzip member, strips a simple external SVG document type declaration without loading it, and rejects
  internal DTD subsets/entities, scripts, XInclude, base URIs, stylesheets, and non-fragment resource
  references. It parses source dimensions without allocating a source-sized raster. Its
  display entry point renders directly to a bounded target surface, while ordinary `DecodeImage`
  calls retain intrinsic pixels for editing, sampling, and full-source histogram work. The decoded
  source-kind flag comes from content dispatch, so file-backed SVG requests remain vector-backed
  after another owner has cached source pixels or when the filename suffix is wrong. Histogram
  preparation computes its spectrum from a separate full-source snapshot while the visible frame is
  rendered at target size. Thumbnail and visible spread preparation use the same renderer with
  upscaling disabled only for thumbnails, avoiding source-sized display/thumbnail rasters. Intrinsic
  font-relative dimensions use librsvg's computed root font size; older supported librsvg versions
  use their compatible dimension query. SVGZ prefix probing is bounded and distinguishes vector
  gzip content from other gzip files; folder scans still include only recognized image suffixes.
  JPEG cancellation is checked before opening, after header parsing, between 16-row scanline batches,
  before color conversion/resampling,
  and before publication. APNG parsing/composition, QOI expansion, and PNM conversion check bounded
  chunk, row, or pixel batches. WebP checks frame and row boundaries; HEIF/AVIF source callbacks
  observe cancellation during reads, and their row conversion does too. HEIF checks image-handle
  dimensions before decoding pixels; AVIF applies its pixel limit before parsing and checks parsed
  dimensions before frame decode. JPEG XL checks around decoder input events and during pixel
  conversion. STB observes cancellation in its reader callbacks and output conversion, RAW registers
  LibRaw's progress callback, and JPEG XR performs one opaque full-frame codec copy followed by
  cancellable pixel conversion because the supported jxrlib build rejects non-origin rectangles.
  A codec operation already in progress may finish before its next supported cancellation checkpoint.
  callback exception boundaries remain in place, and callbacks are never thrown across C codec frames.
  Decoded frames carry alpha-presence metadata so opaque-image textures can keep blending
  disabled. The giflib decoder preserves each GIF frame's encoded centisecond delay and marks the
  decoded image so playback can keep those delays source-locked. It validates the logical screen
  before frame work and consumes rows sequentially with cancellation checks rather than retaining
  every complete giflib raster; the reader caps GIFs at 16,384 frames and the shared 512 MiB
  decoded-frame limit. If giflib is unavailable, the
  built-in `stb_image` path still returns a GIF's first frame; animation delays and compositing
  require the giflib decoder.
- `image.cpp` keeps the scalar resize algorithm as the pixel oracle while caching complete resampling
  kernel sets in a shared 8 MiB LRU keyed by source axis, target axis, and filter. Kernel construction
  and eviction destruction happen outside the cache lock, incomplete/canceled kernels are not retained,
  and unchanged axes skip their scratch buffer and resampling pass. Color-cast response values are
  computed once per channel value before the pixel loop. `thumbnail_resampler` retains its transparent
  path and selects an opaque path only when source metadata proves every alpha sample is opaque; both
  paths preserve the characterized output bytes.
- `cache_budget`, `image_cache`, `display_image_cache`, `display_prefetch_planner`,
  `display_preparation_controller`, and
  `display_upload_scheduler`: aggregate cache accounting,
  source-aware decoded-image retention, nearest-first decode completion, and threaded picture-level
  processing/scaling of renderer-ready frames. A selected-source decode can carry independent
  completion observers alongside its request owner's callback; observers can join queued or in-flight
  work without replacing the callback that owns the selected load, and receive the same shared result
  or structured failure. Decoded-cache idle covers the queue and active decodes. The worker can
  signal idle before invoking owner callbacks, so consumers waiting for publication must observe
  the callback itself. Decoded, display, and thumbnail caches use the same
  structured `SourceKey` equality and hashing. Display keys add frame, effective processing controls,
  target geometry, and quarter-turn orientation, so disabled controls normalize away while an active
  adjustment, animation frame, or spread rotation cannot reuse different pixels. Renderer lookups use
  the `SourceDescriptor` already captured by the active `FileList`; they do not stat the path on each
  render or pan. Workers validate the descriptor before opening and before publishing. A stale worker
  result is discarded and emits a notice containing its exact previous key plus the observed
  descriptor, including an invalid descriptor when the source is missing. The SDL owner applies the
  notice only if the active file list still contains that exact previous key, then rebuilds requests
  from the refreshed descriptor. If the selected source changed, Viewer reloads it before the new
  descriptor can own current pixels. A noncurrent refresh retires affected display-prefetch and
  double-page state; changed partner dimensions or modified-time reordering rebuild the visible
  spread while keeping the selected path anchored. An accepted whole-list replacement retires all
  index-bound prefetch and spread state before rebuilding against the new order, while preserving the
  selected path and current pixels. Explicit reload and application-owned writes use the same refresh
  path.
  Rotated spread partners are oriented on the worker before final slot-size resampling; unrotated
  image requests retain the same processing path. JPEG display requests use native reduced DCT
  decode with swapped target axes for quarter-turns before exact scaling, without requiring a
  retained full-resolution source frame. Raster selected display requests clamp their preparation
  target to the effective source dimensions before key lookup. SVG requests retain the view target
  for librsvg rendering, bounded by the decoder's axis and pixel limits, while preserving intrinsic
  source dimensions for viewport math and metadata. SVG thumbnail preparation renders directly to
  its bounded row size without enlarging small sources. The renderer destination remains viewport-sized,
  so enlargement scales the source-resolution texture and pan changes only its position; neither needs
  another prepared frame. A larger cached representation may serve a smaller request only when source,
  frame, orientation, histogram, and effective processing keys match; the planner protects that
  retained texture instead of queueing a duplicate fitted frame. Rotated double-page partners clamp
  against the source dimensions after quarter-turn orientation, and spread admission estimates
  canonical prepared requests. If a retained higher-resolution anchor makes the pair exceed the
  shared budget, the viewer retries admission with the fitted anchor request before selecting the
  single-page fallback. Neighbor
  planning uses a separate fitted snapshot, preserving normal fitted frames while the selected image
  is in actual-size, manual, or fit-relative zoom. The planner caps its
  source-probe window at 512 candidates, sums each fitted request's estimated frame bytes, and plans
  against the configured retained-cache capacity; priority-aware admission evicts lower-priority
  entries when needed. Window
  and thumbnail-panel resizing update geometry immediately but hold neighbor rebuilding until the
  existing interaction quiet period expires. Active display-work diagnostics use each in-flight request's
  current priority and effective work class, so a promoted neighbor keeps its active-spread upload
  eligibility across an empty prefetch cancellation. Explicit display-work cancellation retires the
  active background class as well as its desired-key membership, so empty prefetch preserves only
  still-desired spread requests and cannot revive a retired partner. Decoded-image promotions
  likewise use the effective class for cache admission; header-only JPEG dimension requests use
  the decoded worker without retaining full-resolution pixels. The viewer captures a bounded
  neighbor window with catalog, descriptor, current-index, direction, fitted-prefetch viewport, and
  per-file processing snapshots. `display_prefetch_planner` probes missing JPEG and SVG/SVGZ dimensions
  and builds requests on a worker. SVG neighbors use file-backed vector requests with the same keys
  as selected display preparation, bypassing intrinsic pixel decoding in generic neighbor prefetch.
  The direction-preferred immediate candidate is planned alone; only after its display texture is
  ready or its request is terminal does the viewer admit the opposite immediate candidate, followed by
  distant JPEG/SVG planning and generic-raster decode prefetch. This prevents a slow opposite header or
  distant raster read from delaying the image the user is most likely to open next. Planner estimates
  use the configured retained-cache capacity, while priority-aware admission handles eviction of
  lower-priority retained entries. When a neighbor cannot fit alongside pinned content and no retired
  allocation can return capacity, the renderer reports a terminal skip so later phases can proceed;
  it retries while an actual retirement is pending. A static decoded neighbor remains protected until
  its display frame is prepared; after that, its full-source decode yields to the prepared frame and
  renderer texture in shared-cache admission. Compatible immediate-neighbor textures and uploads stay
  protected while the first phase runs, while obsolete geometry or processing variants remain evictable.
  Planner snapshots of reusable textures
  are hints only: the renderer thread rechecks live texture and upload residency before resolving a
  source, and requests preparation again if the captured representation was evicted. A pending upload
  remains unresolved until final texture publication or a terminal upload outcome. Fitted targets
  may exceed intrinsic dimensions and retain the shared prepared-frame budget, nearest-neighbor
  priority, and backing-source admission.
  The captured request also carries whether
  the information overlay's histogram is visible; that flag reaches decoded and file-backed neighbor
  requests and participates in snapshot validation, so the selected image can reuse the matching
  source-spectrum representation. Histogram-bearing JPEG preparation uses full-source pixels.
  Renderer texture entries keep the worker-prepared source dimensions, transparency, and a proof that
  the source is a single-frame static image. When a static JPEG or raster is selected after its decoded
  pixels have been evicted, Viewer checks those fields against the current viewport, processing, and
  histogram key; a compatible texture seeds document geometry and commits without another source read.
  The geometry check starts from the active viewport mode, so fit-relative zoom is recalculated against
  each candidate image's dimensions instead of treating the previous image's absolute scale as fixed.
  The same metadata check covers retained in-progress uploads, whose prepared pixels and band progress
  are promoted into the selected path. Generic file-backed raster requests preserve decoded frame-zero
  cache identity and revalidate the static-image proof on their worker if a new target must be prepared;
  JPEGs keep their JPEG-specific decode path. Animated inputs continue through the ordinary
  decoded-source path. A cached static spread partner can be prepared again when its retained frame
  lacks detail for the current spread slot; known source dimensions no longer suppress that work.
  Source pixels stay lazy until an edit or other operation needs them.
  The SDL owner applies results only when
  those captured revisions and viewport still match. Pan and replacement cancel obsolete planner work.
  Viewport invalidation retains the publication batch for a still-current active-spread dimensions read,
  while source or mode
  replacement deactivates that request's batch. A decoded insertion that cannot fit prunes queued
  speculation only; foreground and active-spread work continues draining, including metadata-only
  partner requests. Neighbor-batch bookkeeping releases decoded aliases after the display cache
  accepts a request; an active-spread batch may retain its required decoded partner fallback.
  Active-spread queued and active requests count as foreground source demand so
  visible thumbnails and list scans yield until the partner is ready.
  Speculative display preparation reserves completion capacity before processing: at most two
  in-flight or unconsumed speculative frames and 64 MiB of predicted pixels. Active-image and
  active-spread work bypass those speculative limits. When a neighbor request shares the key of
  an active spread, the spread keeps its work class while queued, running, or waiting for upload.
  Replacing the neighbor plan also preserves that demand until the presentation owner cancels it.
  Oversized speculative requests are skipped at
  admission, and workers wait when a valid speculative result cannot fit; cached speculative
  completions wait as metadata until a slot is free. Consuming, promoting, canceling, or rejecting a
  result releases its reservation. Thus a paused renderer cannot let completed speculative pixels
  grow with the neighbor window.
  Reselecting a canceled display key queues fresh work. The old worker retains its cancellation
  token until it exits, then another worker can start the replacement for that key.
  Borrowed-image entries persist whenever needed to carry a temporary reservation through upload;
  performance tracing also tracks borrowed images without a reservation for byte diagnostics.
  Retirement deduplication uses the pending queue and active worker owner; the
  worker keeps each active frame alive until all external pixel handles are released, then performs
  the final destruction itself. Retired byte totals come from queue and active-worker metadata, so
  diagnostics never acquire a temporary pixel owner. Shutdown stops preparation workers before
  retirement; it joins after draining when no external handles remain, and returns while the shared
  retirement state finishes later when a valid handle survives.
- Worker source reads and CPU processing across decoded-image, display, thumbnail, dimension,
  EXIF, file-list, Browse, and archive tasks use the shared coordinator described above. Cache workers
  catch exceptions from injected decoder/processor callbacks, retain a structured last failure in
  diagnostics, release RAII admission permits, and continue servicing later requests. The EXIF worker
  publishes a terminal, metadata-cleared failure for a current-generation reader, validator, or
  admission exception; cancellation and replaced generations remain unpublished. JPEG and supported
  archive loops observe cancellation at bounded checkpoints; a call already blocked in filesystem I/O
  or an opaque codec may finish before its owner discards the result.
- `input_commands`: SDL key chords to shared JPEGView command IDs, the configurable Space/Shift+Space
  image-navigation direction, and held-navigation repeat state (including when Shift is permitted).
- `desktop_association`: user-local desktop entry generation and atomic XDG MIME default updates.
- `atomic_file`: unique same-directory temporary files for settings, Recents, per-image levels, and
  desktop association writes. It checks buffered output, sync, close, and rename before publishing,
  preserving the previous file when a write fails and avoiding collisions between concurrent saves.
  Callers can also request atomic no-replace publication for destinations whose overwrite was not
  confirmed.
- `persistence_worker`: one serialized writer for interactive settings, Recents, and per-image-level
  snapshots. Requests own their destination and value snapshot, pending writes to one destination
  coalesce to the latest snapshot, and completion wakes the SDL event loop without exposing its file
  handles or settings state. A newer generation removes any older undrained result for its
  destination; explicit actions can carry a success message for their terminal UI status. The
  Viewer updates that shared title only while the matching action still owns it, and image-bound
  statuses expire when selection changes. `Stop()` drains accepted writes during shutdown; atomic
  flush and sync work therefore does not block interactive event handling.
- `transparency_pattern`: accepted background setting values and checkerboard tile colors.
- `settings` and `sort_mode`: persisted configuration (including the transparent-image background
  choice, default picture-level values,
  fixed crop dimensions/units, user crop aspect, the explicit crop-selection mode (disabled by
  default), zoom-navigator visibility, magnifying-glass size/zoom, the validated window-title
  pattern, global double-page/manga-mode
  defaults, the default-enabled `manga_mode_inverts_left_right` preference, the default-disabled
  `spacebar_navigates_images` preference, the default-enabled `folder_wrap_around` preference, and
  the default-disabled `fit_relative_zoom_mode` preference, and configurable custom playback values
  whose defaults match the existing 3-second slideshow and 25-fps Movie start actions),
  plus stable sort-mode values. Applying prepared list scans preserves the live folder-wrap value,
  so editing the setting does not require canceling or repeating a directory scan.
- `advanced_configuration_model`: category and row metadata for persisted settings that lack a normal
  context-menu command, including the Behavior category's fit-relative zoom and custom playback
  values, with a transient `ViewerSettings` draft, value bounds, text editing, and
  selection/scroll transitions. It performs no file I/O; Apply is routed through the existing settings
  serializer by the SDL adapter, while Cancel drops the draft.
- `recent_files`: normalized absolute MRU image rows with one image per parent folder, a separately
  bounded per-file `ViewportSnapshot` LRU (absolute and fit-relative zoom) and independent bounded
  double-page/manga-mode snapshots,
  ordered row removal/restoration for the Recents dialog, plus tolerant atomic persistence in the
  XDG state directory. Virtual archive-member paths remain logical recent identities while source
  validation and cache freshness use the backing container. The recent database is independent from
  viewer settings and performs no image or directory scans while loading. `RecentImageLoadState`
  tracks the selected pending path and its viewport separately from the last successfully loaded
  history owner. It commits the Recents row and loaded-path ownership only after the selected frame
  is uploaded and accepted by the renderer; `LoadCurrent` only starts asynchronous preparation. The
  outgoing owner's viewport and D/J modes are saved once while that owner remains
  committed, so a cold-image continuation or replacement cannot overwrite them with the pending
  image's restored modes. Direct snapshot writes require the selected path to remain the committed
  owner. Saved per-image viewport snapshots are restored only for explicit Recents-tab opens;
  ordinary previous/next navigation carries the current fit/zoom/actual-size mode and scale even
  when the target has an older snapshot. Double-page and manga-mode restoration remains a separate
  policy. Viewport restoration resolves the selected identity before retiring its pending request:
  a matching pending selection keeps its captured snapshot, while an ordinary reversal uses the
  current navigation snapshot; only an explicit Recents open reads the selected path's saved view.
  Viewport mode changes update the pending snapshot so a selected-image
  continuation applies the latest user intent. Viewport and rotate/mirror actions share one
  source- and generation-bound sequence and replay from the incoming snapshot after the required
  dimensions or pixels arrive, so unknown geometry never substitutes the outgoing image's scale.
  The queue admits at most 256 actions; at capacity it rejects later actions without altering
  accepted state and exposes that limit in the pending title. Startup catalog completion keeps a
  matching provisional cold-header request and its
  queued input when selected path and source identity still match. Header continuation preserves the
  effective picture-level processing selected while the request was pending. While matching header,
  decode, or display-frame work is pending, generic title refreshes retain its loading status. A
  successful renderer commit starts snapshot saving for the new owner; canceling or replacing selected
  work drops only its pending snapshot and intents.
- `pending_image_intents`: ordered viewport and rotate/mirror actions plus slideshow-transition
  requests attached to the active selected-source generation across header, decode, and display
  stages, with a 256-action cap and
  deterministic rejection of overflow, plus deferred EXIF-date actions attached to the
  metadata generation. Header and metadata work can finish in either order; an EXIF-date update waits
  for both matching metadata and successful image commit so it cannot invalidate an in-flight header
  read by changing the source modification time.
- `viewport`: fit/fill/manual zoom modes, optional fit-relative scale base and
  preset/step/snap calculations, source-pixel plus fit-relative zoom readout formatting, relative
  navigation snapshots, a fitted prefetch snapshot independent of the selected image's transient zoom,
  pan state, destination geometry, and panning bounds that keep the viewport inside the image.
  Fit-relative calculations follow the `ZoomMath.cpp` model from
  [andrewvladved/jpegview](https://github.com/andrewvladved/jpegview/blob/9dcd25766585be5fb65ca6a26c0a6beb46346112/src/JPEGView/ZoomMath.cpp);
  the mode remains disabled by default.
- `zoom_navigator_model`: responsive overview geometry, visible-image mapping, pointer conversion,
  and click/drag pan calculations for the transient zoom navigator.
- `magnifying_glass_model`: lens enable/size/zoom state and bounds, wheel-modifier transitions,
  and pointer-centered mapping from a clipped image source crop into lens content geometry.
- `resize_model`: resize-dialog values, aspect-ratio coupling, limits, filter selection, and pure
  focus/text-editing transitions. The New Size percentage slider derives a valid range from output
  dimensions and the pixel cap, keeps the percentage field and proportional dimensions synchronized,
  and occupies its own keyboard-focus stop.
- `context_menu_model`: the complete menu catalog, state-derived enablement/checkmarks,
  compact/advanced filtering, actionable-item keyboard navigation, and deterministic letter
  mnemonic assignment with duplicate-letter matching/cycling. Mnemonics are assigned to the full
  catalog before compact filtering so commands shared by both views keep the same letter and
  underline position. Open With results and the compact-only “Show Advanced Options” row receive
  their letters after built-in commands, so installed applications cannot change shared shortcuts.
  The context-menu renderer measures labels, shortcuts, and underlines when the menu contents,
  window size, or font changes. Hit testing and painting share the prepared subcolumn geometry.
- `playback_scheduler`: wrap-safe animation, movie, and slideshow timing expressed as Viewer actions.
  Animation and Movie deadlines use optional state so tick zero remains a valid wrapped deadline.
  The slideshow wake deadline rounds fractional milliseconds up to the first tick eligible to advance.
  It tracks explicit user freeze separately from image readiness and temporary modal suppression.
  GIF centisecond delays are normalized by the decoder to milliseconds, with missing or zero delays
  defaulted to 100 ms and nonzero delays clamped to at least 20 ms. Loop counts describe
  total sequence passes: the GIF decoder converts a positive Netscape repeat count to repeats plus
  one, preserves explicit zero as infinite playback, and defaults a missing looping extension to
  one pass. Normal animation playback uses
  embedded per-frame delays; an explicitly selected Movie FPS overrides them for GIFs as well as
  other animated formats. Faster/slower controls create a per-image uniform delay override for every
  animation. Reset clears a manual delay override or exits Movie mode for the current animation and
  resumes its embedded frame delays. The scheduler receives a per-image delay limit: 655,350 ms for
  GIF and 60,000 ms for other formats; manual overrides use the same limit.
  User-initiated file navigation leaves Movie mode so the selected target is not immediately replaced
  by another playback advance; Movie-generated navigation retains the mode across files.
  Manual frame stepping wraps only within the current animation and freezes every playback deadline,
  including Movie's folder-advance deadline; resuming a manually held last frame continues from that
  frame, while a naturally exhausted finite animation restarts from frame zero, including when Movie
  FPS is selected. Starting Movie returns the required frame action through Viewer's presentation
  path before readiness resumes. Finite exhaustion
  carries an overlay invalidation even when no frame or file action is returned, so the playback
  status refreshes before the event loop returns to idle. Changing or resetting
  a delay override or Movie FPS selection returns timing to native animation mode when source delays
  are restored. The GIF information overlay reports the effective rate from the current frame delay,
  or the selected Movie rate while Movie mode overrides source timing. Temporary modal suppression
  still preserves the separate user play/freeze intent and starts a fresh interval when the modal
  closes. The custom slideshow interval (0.1–3600 seconds) and custom Movie rate (1–100 fps) are
  settings supplied by Viewer when its playback menu is built and when the matching start action is
  dispatched; the scheduler remains independent of settings storage.
- `pending_browse_input` binds a deferred Return to the directory listing generation. It owns
  up to 64 subsequent text and navigation events by value and rejects overflow. The viewer
  detaches the batch before activation so a second pending Return can capture its successors.
  Closing, switching tabs or replacing the listing cancels the previous batch.
- `file_dialog_model`: filename filtering in Browse and full-path filtering in Recents, name/date
  sorting, UTF-8 editing, selection, paging, independently
  clamped viewport scrolling, proportional scrollbar thumb geometry and row-offset mapping, focus
  restoration, pane-aware preview image sizing and testable filename/details footer allocation,
  one authoritative entry collection with exact path lookup and filtered/sorted row indices,
  cancellable background filesystem/archive listings with both row orders prepared on the worker,
  and directory summaries (including supported archive containers in the directory count), bounded
  background source-metadata lookup for Browse and Recents rows, encrypted-row marking,
  caller-preserved row order for recent MRU entries, and replaceable previews for a focused image or
  a directory's first image.
  Preview results carry original source dimensions and byte size; archive-member sizes come from
  uncompressed member metadata. Filesystem row sizes and modification times are captured during
  directory enumeration. Descriptor/catalog capture for Browse and Recents stays on the file-size
  and preview workers; event-thread row rebuilds use path placeholders rather than opening cold
  archive catalogs. File-size work starts with the selected and visible rows and completion delivery
  is capped per UI update. Each preview request carries its requested descriptor and validates a valid
  identity before and after reading; a stale completion returns both the requested and observed
  descriptors for exact refresh. The SDL owner refreshes and invalidates only when their `SourceKey`s
  differ; an unchanged invalid key keeps its terminal missing-source error without resubmitting it.
  Filesystem directory scans and focused-preview enumeration admit bounded iterator/status batches,
  including empty-directory iterator opens, and release source-only leases before paired descriptor or
  archive work. Partial results are discarded and retried after a foreground yield.
  Replacing queued or ready previews records cancellation on the event
  thread; a stale active result records cancellation on its worker, once per discarded task.
  Image-dimension and archive-member size lookups stay off the SDL event thread.
- `overlay_layout`: content-sized filename/EXIF panel geometry and window clamping.
- `viewer_chrome`: renderer-independent overlay and navigation-panel paint plans, including icon
  primitives, hit regions for the EXIF GPS map link, fit-relative scale labels, dynamic labels, and
  tooltip placement.
- `thumbnail_repository`: non-blocking pixel-storage interface. Viewer receives the current
  `InMemoryThumbnailRepository` through its factory; persistent storage remains a future feature.
- `thumbnail_panel_model` and `thumbnail_resampler`: strip geometry and current/marked row state,
  nearest-first cache scheduling from a catalog refreshed when membership, order, source identity,
  or descriptor metadata changes. The viewer pairs each `FileList::MutationRevision()` and
  `FileList::DescriptorRevision()` with a monotonically increasing owner revision whenever it
  replaces the whole `FileList`, including dropped inputs and clipboard transitions.
  Applying a prepared background sort advances the mutation revision again, so a thumbnail catalog
  refreshed against the old order while sorting is pending cannot remain marked current.
  `SetCurrent` updates priority without visiting a full catalog; finite cache capacities select a
  nearest-first working window, while the viewer's full-list capacity keeps every active source
  eligible. `TakeNext` emits a bounded batch, and evictions outside the working window are not
  requeued until navigation or capacity makes them eligible. Navigation keeps useful in-flight work
  valid. Completion identities carry the source index, catalog revision, and target-geometry
  revision, so removed or reordered entries and old-size pixels cannot be published through a stale
  index. Thumbnail cache, queued work, failures, and results are keyed by `SourceKey`; catalog updates
  evict only identities no longer present. The viewer passes each entry's captured descriptor to
  cache planning, and source changes or incompatible geometry invalidate old thumbnail pixels while
  navigation and sorting keep unchanged ones. Renderer-texture invalidation erases by the exact
  structured keys returned by the scheduler, so bulk list replacement performs one lookup per
  evicted identity rather than rescanning the full texture map for each removed path.
  cancellation/LRU and decode-failure policy, memory sizing, alpha-preserving antialiased
  source-area reduction, and low-priority thumbnail preparation from either completed neighbor
  display frames or file-backed requests. One worker performs file reads, JPEG dimension lookup,
  reduced-DCT JPEG or ordinary image decode, and resampling; its prepared-frame reuse queue remains
  bounded to two queued requests. Completion publication reserves capacity before preparation and
  is capped at two in-flight or unconsumed results and 16 MiB of predicted pixels; invalid or
  oversized geometry is rejected at request admission. The worker waits for renderer consumption or
  cancellation to release a reservation, while canceled and uploaded thumbnail buffers move to a
  worker-owned retirement queue. Shutdown drains that queue without event-loop activity, or leaves
  its shared state running while an external pixel handle remains. Retirement deduplication uses an
  indexed identity set so clearing a full active-list thumbnail repository remains linear in the
  number of retained images; active-owner matching must still distinguish a reused address from the
  shared owner currently being destroyed. Accepted application exit skips the remaining update/render
  cycle and hides the window before orderly worker and renderer cleanup. When a prepared-frame request
  displaces farther queued file work,
  the admission returns that file request's identity to the scheduler for retry. `TickThumbnailPreload`
  only admits requests, consumes one completion
  at a time, validates the catalog revision, file index, source key, and target geometry, and uploads
  textures on the renderer thread. Failed decodes are tracked separately from cached
  pixels, while failed texture uploads retain their prepared pixels for retry. The viewer supplies
  the active double-page partner index so both displayed spread pages receive active-row styling
  without moving the panel's centering or changing which row represents the navigation index.
  Thumbnail diagnostics include unique display-source bytes held by queued and active requests.
  Work intersecting the strip uses `visible_thumbnail`; offscreen retained rows use
  `distant_speculation`. The selected class follows requests through source reads, decode,
  resampling, worker source-pixel reuse, and renderer upload.
- `interaction_work_policy`: pure foreground-demand aggregation and monotonic-clock policy that maps
  pan, zoom, resize, crop/navigator
  drag, held navigation, wheel activity, capture state, foreground demand, and visible thumbnail indices
  to permitted work classes. It holds distant work for 250 ms after the last activity or capture release,
  keeps active image/spread work eligible, and permits visible thumbnails only when they cannot compete
  with pending foreground source work.
- `work_batch_gate`: serializes completion publication with batch deactivation. Once an owner deactivates
  a prefetch batch, callbacks already copied by a worker cannot enqueue new work after cache cancellation.
- `display_texture_pins`: named, fixed-size views of renderer-thread texture owners and scoped
  borrowed-texture handoff. The same pin roles feed spread protection assembly, active-tier
  preservation, eviction, and active-working cleanup; pin lifetime remains distinct from ordinary
  cache priority. A borrowed outgoing display texture receives a temporary capture pin before an old
  transition is cleared, then the new transition takes its pin before that temporary pin is released.
  The views are consumed synchronously so eviction checks do not copy keys or allocate. All SDL
  texture operations remain on the renderer thread.
- `renderer_thread_resource`: move-only renderer-thread handles for the SDL window and renderer,
  with explicit renderer-before-window reset ordering.
- `renderer_texture_owner`: the renderer-thread owner for image, display, thumbnail, preview, and
  partial-upload textures created by Viewer. It performs image texture creation, upload, and
  destruction and provides a final live-handle drain before SDL renderer teardown. Cache maps keep
  keys, admission reservations, and non-owning texture references; cache policy remains in the
  existing cache owners. Each allocation record keeps dimensions and nominal BGRA bytes. A standalone
  current-image texture also keeps one `ActiveWorkingData` reservation there until
  `SDL_DestroyTexture` returns; current, transition, and retained roles only move its destruction
  right, so borrowed aliases do not add charges. A matching retained borrower may receive the right
  from a canceled transition. When the retained fallback is replaced, its standalone destruction
  right moves to the same bounded renderer-retirement queue used by obsolete display textures. The
  replacement is presented before ordinary queue maintenance destroys it; its allocation record
  keeps the working charge through actual SDL destruction. Viewer clears pending, active, current,
  and retained roles and drains queued owners before the owner's final drain. Borrowed transition
  blend and alpha state is restored before its cache key is demoted. If handle tracking cannot
  allocate, the owner destroys the newly created texture and returns null, preserving the callers'
  existing defer-and-retry contract.
  A single Xvfb/OpenGL trace of a 400x1600 edited standalone with its 160x120 neighbor already
  uploaded measured 3.97 ms input-to-present before this change and 3.99 ms after it. The old texture
  was destroyed 0.08 ms after keydown and before presentation in the baseline; after the change it
  stayed charged for about 251 ms after the first replacement presentation and was destroyed when
  the existing interaction-aware drain resumed. These single-run timings show the ordering change,
  not a repeatable latency improvement or accelerated-driver memory cost.
- `text_renderer`, `chrome_renderer`, `context_menu_renderer`, `file_dialog_renderer`, and
  `editing_dialog_renderer`: SDL drawing adapters that consume prepared paint snapshots and share
  narrow renderer/font services. The editing adapter renders free-rotation controls from a paint
  snapshot; Viewer still owns the dialog and decides when to draw. The adapters own renderer-facing
  helpers and do not become alternate state owners.
- `editing_dialog_layout`: pure resize-dialog geometry. It keeps the ordinary single-column layout
  at normal sizes and reflows fields into two columns when a large configured font and short window
  would otherwise put editable fields underneath the action buttons.
- `image_info_model`: stable image-position, dimensions, date, and file-size presentation, plus
  validation and single-pass expansion for the configurable window-title pattern. It caches title
  and information-line formatting by the relevant source, catalog, metadata, and display state, and
  tracks the last title sent to SDL. Animated GIF playback lines include the effective frames-per-second
  rate and refresh when the displayed timing, playback mode, or selected Movie rate changes.
  Archive-member titles and overlays use the uncompressed member size carried by the captured source
  descriptor, not the backing container size.
- `exif_metadata_worker`: cancellable, generation-checked optional EXIF/comment reads. Results carry
  the captured `SourceKey`; Viewer applies metadata only when both source and request generation
  still match, so slow metadata cannot delay initial image presentation or overwrite another image.
  Filesystem/archive freshness checks, including the final pre-publication check, run outside the
  mutex shared with event-facing requests, cancellation, and result polling. Archive-member reads
  retain foreground-yield reasons from nested archive callbacks and reader checkpoints, release
  paired source/CPU admission before waiting, then retry the same still-current generation after
  foreground work clears. Replacement, cancellation, and shutdown wake that wait; genuine
  source-unavailable and processing failures remain terminal results.
- `system_font` and `bitmap_font`: desktop-font discovery, UTF-8 shaping, measurement, rasterization,
  and exact embedded-glyph ink bounds for crisp renderer overlays such as menu mnemonics. The
  viewer, file browser and editing dialogs share `SystemFont::ClipText`. It measures complete
  UTF-8 characters, keeping the beginning of a label or the end of an input field. The
  size-indexed atlas contains each real monochrome Terminus bitmap strike as a separate array, so
  glyph offsets remain bounded and no scaled outline glyphs are introduced. Bitmap widths use
  the strike's fixed advance multiplied by the byte count of the printable ASCII label.
  `ui_font_settings`
  resolves automatic pixel sizes from SDL display DPI and exposes only real strikes in bitmap mode;
  system mode uses Pango for ASCII and Unicode at the selected pixel size. Viewer refreshes this
  configuration on startup and display moves, while `TextRenderer` drops cached font textures when
  its configuration revision changes. `SystemFont` reuses shaped widths and clipped strings for up
  to 512 labels of at most 4096 bytes each. It checks text, scale, clipping width and ellipsis
  position, and invalidates these measurements on font changes. Printable bitmap labels use
  fixed cell counts for clipping. The SDL adapter creates printable-ASCII bitmap-font textures
  with nearest-neighbor sampling while keeping best-quality sampling for image textures, preventing
  filtering from adding pixels to blank glyph cells. Make embeds
  `third_party/terminus-font-license.txt` for the entrypoint's `--font-license` option so the
  attribution and full license travel with the executable in every distribution.
- `app_icon`: extraction of the application icon embedded from the upstream ICO resource.
- `batch_copy`: pattern expansion, previews, and pure dialog focus/selection/scroll transitions.
- `desktop_applications`: freedesktop application discovery and command planning. An expanded
  menu requests a scan from a dedicated worker. Closing or replacing the menu cancels that
  generation, and only matching results can update the active image's menu.
- `external_commands`: pure argv plans and fallback order for printing, wallpaper, clipboard,
  desktop opening, trash, lossless JPEG crop, and lossless JPEG transforms.
- `external_process`: structured `posix_spawnp` execution, atomically close-on-exec pipes, prepared
  spawn file actions, process-group cancellation and reaping, bounded clipboard output, and
  detached-child launch. It does not run allocation-heavy application code after `fork`; scoped
  pipe and child ownership also closes and reaps resources if output buffering fails. The clipboard
  writer's owner child remains alive after its encoded input has been delivered.
- `file_operation_service`: one worker for immutable save, clipboard, batch, lossless JPEG, print,
  wallpaper, timestamp, trash, registration, and desktop-launch requests. Requests never wait for
  filesystem or child-process work on the SDL thread; each completion carries an operation ID and
  captured owner generation and is applied by Viewer only after the matching request is checked.
  Both EXIF date actions require the complete timestamp and reject local dates or times that
  `mktime` would normalize before changing a file's modification time.
  Batch cancellation stops at file boundaries and reports completed changes without rollback. Each
  copy is prepared in a mode-0600, non-image `.tmp` sibling and published without replacing a
  destination created after its existence check, so readers see only complete files; content is
  copied in cancellable bounded chunks while the temporary stays mode 0600, and failed or canceled
  copies leave no partial image behind. Source permissions and modification times are restored
  after transfer and before publication. Batch rename uses `renameat2(RENAME_NOREPLACE)` and falls
  back to a same-filesystem hard-link followed by source unlink when that primitive is unavailable.
  The fallback moves symlinks themselves and fails on cross-filesystem moves; if source unlink fails,
  both names may remain and the operation reports failure. Lossless JPEG results use the same
  private `.tmp` sibling policy;
  newly absent destinations use atomic no-replace publication, while replacing an existing
  destination requires confirmation and uses atomic rename after the codec succeeds and permissions
  are restored. In-progress outputs stay hidden from image scans. Encoded saves, print preparation,
  and wallpaper-cache images also use private non-image siblings and atomically publish after format
  encoding succeeds; the writer receives the selected output format separately from the staging
  filename. New save targets use atomic no-replace publication, while confirmed existing targets
  retain their prior mode and use atomic rename. Viewer captures the overwrite decision with the
  pending image-operation output path before asynchronous source/pixel preparation; file submission
  consumes that captured decision instead of the dialog's later state. Symlink save destinations
  continue to address their resolved target. Once printing,
  trash, or wallpaper commands have launched an irreversible side effect, ordinary request
  cancellation no longer terminates them; the worker waits for exit and publishes the actual success
  or failure without relabeling that completed command as canceled.
  Source reads share `SourceWorkCoordinator`; source-plus-CPU work is admitted as a pair, and scoped
  context lets nested EXIF readers reuse that admission. Clipboard PNG encoding uses a source+CPU
  pair; its subsequent temporary-file read uses source admission only. Both permits are released
  before waiting on the clipboard helper. Pasted bytes are capped before a temporary image is
  published. Printing releases its CPU permit after PNG encoding, then retains source admission while
  the printer reads the prepared file. Temporary-image cleanup uses source admission for the same
  file path, so it waits for an active reader before removing the file and its private directory;
  unpublished operation outputs use scoped cleanup on every exit.
- `exif_reader`: bounded JPEG APP1/COM segment traversal and comment parsing; embedded TIFF data is
  handed to `tiff_metadata_reader`, which also reads the IFD0 orientation tag.
- `image_metadata_reader`: selected-image metadata dispatch from the detected content signature.
  JPEG, standalone TIFF, DNG, PNG, APNG, and WebP content share the existing worker and
  source-generation checks; directory scans do not probe metadata for every listed image. A PNG
  signature fallback preserves metadata dispatch when the general APNG probe reaches its
  ancillary-chunk size limit.
- `image_metadata_png`: bounded PNG chunk traversal for `eXIf`, including ancillary chunks after
  image data. It validates the eXIf CRC, caps the payload at 64 MiB, and reads TIFF values through
  the callback-backed parser without buffering the whole chunk.
- `image_metadata_webp`: bounded RIFF/WEBP chunk traversal for `EXIF`, including odd-byte padding
  and the optional `Exif\0\0` prefix. It caps the payload at 64 MiB and reads TIFF values through
  the callback-backed parser without buffering image data.
- `tiff_metadata_reader`: bounds-checked TIFF parsing over a memory span or read-at source; large
  TIFF files need only read the header, directory tables, and referenced metadata values. Reads check
  the work context for cancellation and distinguish unreadable integers from valid zero values.
  Unreadable required headers or directories fail parsing; unreadable optional fields retain their
  per-field IFD0 fallback. Valid ExifIFD values override it. Cancellation rejects the result even
  after an optional read. Signed decimal GPS coordinates are retained alongside the information
  overlay text.
- `gps_map_action`: validation of the configurable HTTP(S) map URL template and locale-independent
  substitution of signed latitude/longitude values. Viewer exposes the action only for metadata
  matching the selected source, through the EXIF location row and a conditional context-menu entry;
  launching the desktop URL handler always requires an explicit user action.
- `sdl_drop_batch` consumes SDL file and text payloads before modal dispatch. Only file paths from
  a complete viewer-owned drop reach the scan worker, in the order delivered by SDL.
- `event_loop_model`: renderer-thread frame invalidation reasons, wrapping SDL tick-deadline
  selection, adjacent pointer-motion accumulation, and a process-wide coalesced completion wake.
  Workers publish their owned payloads to their normal generation-checked queues before notifying.
  The SDL user event carries no payload. An unrelated neighbor upload wakes renderer maintenance
  without invalidating the frame. The selected image, magnifier and spread dependencies invalidate
  presentation by identity. The viewer handles key presses and polls SDL for held navigation.
  A key release still counts as playback interaction, but starts no input-to-present sample or
  redraw. Modal handlers retain key releases, including Right in the context menu.
  `SDL_WaitEventTimeout` sleeps until input or the next
  playback, transition, overlay, held-navigation, retry, or interaction-idle deadline, with a 100 ms
  fallback that drains queues if SDL rejects a wake. An eligible in-progress display-texture upload
  adds an 8 ms continuation deadline between bounded bands; uploads waiting on cache admission do
  not poll and resume when capacity or completion work wakes the event loop. Drawing uses
  non-touching display-cache peeks
  and does not schedule work, apply completions, update readiness, or touch display/thumbnail cache
  recency. Timed effects and visible-thumbnail LRU touches run in the event/update phase. A clean
  static frame therefore leaves the renderer idle until an invalidation or deadline requires another
  frame. Opt-in periodic cache and queue snapshots are sampled from the update phase, independently
  of drawing.
- `perf_diagnostics`: opt-in monotonic timing and cache/queue snapshots. It is inactive unless
  `JPEGVIEW_PERF_TRACE` names a CSV output file; enabled samples enter a fixed-capacity ring and a
  writer thread handles formatting and file I/O. A stack-only `PerfContextScope` carries one of five
  resource-work classes plus event-thread/worker-thread execution through existing synchronous and
  worker paths; generic event, frame, presentation, renderer, and snapshot rows use `unspecified`.
  Source-read and cancellation rows inherit that context, and rows include an opaque numeric thread
  identifier. Direct source readers aggregate callback I/O duration and actual bytes returned for
  stb, giflib, libtiff, libheif, libavif, and LibRaw. LibRaw totals omit legacy compressed-DNG JPEG
  and JasPer handoffs that read through codec-owned streams; successful handoffs receive explicit
  zero-duration `libraw_jpeg_handoff_unmeasured` or `libraw_jasper_handoff_unmeasured` rows. JXR
  retains its decoder-owned filename stream; a count-only `jxr_unmeasured_read` row marks successful
  opens, while actual byte counts and read duration remain combined with decode timing. The work
  classes are active image/spread, focused preview, visible thumbnail,
  nearest navigation neighbor, and distant speculation. Browse/Recents preview decode and resampling
  use worker-thread focused-preview context; replacement cancellations are attributed to the event
  thread for queued/ready work and to the worker for stale active results, while preview texture upload
  uses the same event-thread class. Thumbnail attribution follows current row visibility through its
  event-thread and background-resampler paths. Per-band `texture_upload` rows do not imply that a
  renderer texture is ready; `display_texture_published:<filename>` cache-snapshot rows are emitted
  only after all upload bands, texture setup, and cache insertion succeed. Queue urgency counts remain
  separate.
  Input-to-presentation latency keeps the oldest dispatch until a frame is presented, so a later
  queued input cannot hide an earlier slow one. Synchronous foreground processing/resampling and
  worker operations time the pixel operation once. Event/frame/presentation timings remain in the
  SDL adapter, while decoder and image-preparation stages report their own timings. Cache snapshots
  are sampled once per second to keep their thumbnail accounting scan out of the ordinary frame path.

`main.cpp` remains the SDL composition root. It owns event dispatch and top-level rendering
orchestration, applies file-operation completions, and invokes desktop integrations.
`RendererWindowResources` owns the window/renderer pair, while `RendererTextureOwner` owns image
textures created by Viewer and renderer adapters own their private text/font textures. Viewer keeps
texture-cache keys, pins, reservations, and presentation policy. The
free-rotation preview is a transient Viewer texture with a shared cache reservation; the event phase
checks its session, parameter revision, and document source before upload, and the renderer phase only
draws the prepared texture. The
`FileOperationService` owns slow filesystem operations and process waits; Viewer captures paths,
image pixels, overwrite decisions, and owner generations before submission, then reconciles a ready
result on the SDL thread. Image-session, display-preparation, and presentation controllers
hold source, generation, and readiness state and return value effects. Viewer preserves their
operation order while applying viewport, cache, status, and texture effects. It forwards relevant
input and capture changes to
`InteractionWorkPolicy`, then applies its work-class plan to neighbor admission, thumbnail scheduling,
completed-frame uploads, and the low-priority scan worker. Speculative display and thumbnail work is
cooperatively canceled when it becomes irrelevant; active image and spread preparation retains priority.
Pending active-spread work counts as foreground source demand, pausing visible-thumbnail preparation
and yielding list scans. When neighbor speculation is suspended, a cold JPEG partner receives an
`active_image_spread` header-dimension read; a cold non-JPEG partner receives an
`active_image_spread` decode. Both resolve pair eligibility without admitting adjacent neighbors.
For viewer images, it passes the active `FileList` entry's captured descriptor through decode, display,
thumbnail, metadata, and preview requests. Cold current-image JPEG dimension probes and EXIF reads run
on workers; the first presentation does not wait for optional metadata. A pending current-image JPEG
probe retains the selected per-file or clipboard-return viewport, navigation direction, and startup
context under its load generation, and replacement or cancellation clears that snapshot. Held image
navigation waits for this continuation to finish before it can repeat; the event loop presents the
resumed image before the next repeat. The pending selection remains separate from the last successful
history owner, and its Recents row is committed only after the continuation succeeds. Replacement or
cancellation therefore retains the pending target's stored viewport, while a failed cold probe falls
through to normal decoding and startup failure handling for malformed images.
Timed playback produces no navigation while the current JPEG header is pending and restarts its
slideshow or movie interval from the successful display commit. Rotate and mirror commands wait for
the matching header continuation before materializing pixels; a pending slideshow transition retains
the outgoing frame and starts when the incoming image is ready.
For animated sources, Viewer records the presented frame only after its matching display request
commits. The information overlay reads that committed identity and its matching delay/rate while
another frame is preparing; its cache key excludes the scheduler's provisional frame index.
Manual and timed steps create a provisional frame target without changing `ImageDocument`, the committed
frame index, or current image geometry. The target carries its source, owner generation, document
revision, frame index, target generation, and display-request key. Only a matching renderer-ready
texture can install its frame pixels and geometry and advance the committed identity. A failed or stale
target leaves the last committed frame, viewport, sampler source, and edit source intact and restores
the scheduler to that frame. Viewer carries the selected owner generation on prepared-cache texture
uploads even after the initial display commit, so failure recovery and stale-completion checks use the
same identity as worker completions.
Matching target failures also roll the scheduler back while an image operation owns its pause.
The retained presented frame gains an explicit freeze; releasing readiness or publication holds
for read-only work cannot restart animation or Movie/slideshow folder advancement until the user
resumes or steps. A successful edit that flattens animation explicitly reconfigures playback for
its resulting still image and follows the post-edit playback mode.
The scheduler keeps manual freeze separate from modal/readiness suppression, and a delay override
changes timing without mutating pixels or cache identity. Manual controls are admitted only while the
selected animated frame is ready and no image or file operation owns it.
Pixel-edit workers operate on immutable source snapshots and validate the selected owner, document
revision, and animation frame before publication. The SDL thread creates a replacement texture first,
then applies the new pixels and retires replaced buffers through the shared cache retirement service.
For animated sources, a frame-bound operation snapshots the committed document and holds a pending
frame target from publication until the operation reaches a terminal result. Copy, sampling, saving,
and preview work therefore continue to refer to the visible frame while that target prepares. A
successful edit applies to the captured frame and cancels a now-obsolete target when it flattens the
animation; failure or cancellation releases the hold so a still-current ready target may publish.
The final publication-hold release attempts that commit, then independently restores playback
readiness for the current committed selection, including a retained still whose edit canceled the
target. Nested holds, a pending target, an operation-owned playback pause, initial loads, and failed
or replaced document owners continue to suppress readiness.
An already-pending display completion or failure cannot release an operation-owned hold. Free rotation,
perspective correction, and resize dialogs also hold a pending frame target for their modal session, so
the frame under the editor does not change before Apply or Cancel resolves it.
The free-rotation editor suppresses scheduler advancement separately from display readiness, so a
matching presentation completion can restore readiness without changing the frame under edit. Its
temporary pause removes playback deadlines until close or successful Apply; source-only decode that
finishes after Cancel re-requests the selected presentation so readiness follows the visible texture.
After an in-place save flattens an animation, the scheduler clears active playback and marks the still
ready, allowing a later slideshow or movie to start without loading another image.
Viewport pan/zoom can continue during work and final fit/manual mode restoration uses the live viewport
snapshot. Failure leaves the current document and texture intact; replacing the selected source cancels
the operation. A direct pixel operation cannot pass an earlier queued image intent; if it is accepted
while the matching source is still loading, it starts after the successful display commit and later
queued intents resume after that operation succeeds or fails. Editing an animated image flattens the
captured displayed frame.
Navigation reports a completed move, a hard boundary, or a pending directory scan separately. A timed
advance suspends readiness while its forward-boundary scan runs; if the scan finds no target or fails,
playback stops so its expired deadline cannot drive repeated redraws. Replacing or abandoning that scan
re-arms playback only when no selected-image load owns readiness.
`NavigateImageWithPresentationHandoff` owns the common previous/next capture, fallback restoration,
selected-load, and transition handoff in the SDL Viewer. Its callers keep direction policy explicit:
Movie-driven forward steps preserve Movie mode, and `NextImage` alone turns a forward-boundary scan
result into a scan request.
Neighbor planning receives a bounded captured source and processing snapshot, including valid cached
JPEG dimensions, then applies only results matching current catalog, descriptor, and viewport revisions.
Pan invalidates pending neighbor planning without reading source metadata. A changed-source notice
refreshes only the matching old key.
Explicit reloads and list-changing operations, including successful lossless JPEG crop saves, rebuild
the list. A successful processed-image save refreshes a matching entry's descriptor directly; overwriting
the current image keeps its materialized pixels detached from the refreshed source.
It assembles current viewer state from the captured descriptor for the pure title-pattern formatter,
caches the result, and calls SDL only when title text changes; transient loading and error titles
remain direct status messages. Information-line formatting is likewise cached until its source,
metadata, or document state changes. It reads the persisted transparency pattern and, for frames
marked as containing alpha, paints the matching background beneath the image before alpha-blended
texture rendering. The same renderer-thread helper backs transparent thumbnails and open-dialog
previews; opaque textures retain the non-blended path. It should translate SDL events into operations
on the modules above rather than duplicate their state. Context-menu pointer hit testing also lives
here: the Right key's release activates the row under the pointer, or moves to the next column when
released outside the menu, while key-held pointer movement remains available for click-like selection.
Right-click opens the compact menu, while Shift+right-click selects the expanded menu at invocation.
`sdl_pointer_modifiers` follows keyboard events in dispatch order so a queued release cannot
change an earlier click or wheel command. It falls back to SDL's current state at startup and
after focus loss. Held navigation still polls live key state after presentation.
The measured layout groups whole columns into pages only when they exceed the window width.
Painting and hit testing use the same visible page and side arrows. Selection changes, resizes
and Open With completions reveal the selected command without remeasuring on each key press.

Double-page rotation keeps the current page's already-transformed renderer texture as the spread
anchor and applies the same quarter-turn to its partner in `display_image_cache`. Source page
dimensions remain available for pair eligibility after the current image becomes landscape, while
the model rotates the shared canvas and page placements together. The presentation model still gates
publication on both pages: a transformed anchor is marked ready from its existing SDL texture, and
the spread stays hidden until the partner's rotated frame is uploaded. Rotated partner frames are not
reused as source-orientation thumbnails.

The move-to-trash confirmation draws a small preview from the active-file thumbnail texture when
available, otherwise from the already-rendered current-image texture. An existing thumbnail texture
may be pinned while confirmation is open. It creates no preview decode or pixel resize on the SDL
event/render thread; if no matching renderer resource is ready yet, the dialog shows a no-preview
placeholder alongside the filename.

The Advanced configuration modal is a thin adapter over `AdvancedConfigurationModel`: its category
tabs, visible row count, hit testing, text input, and painting stay in Viewer, while the model owns
only the staged `ViewerSettings` values and their validated transitions. The Appearance category
edits the title pattern as a text setting; a three-line UI legend lists the supported formatter
codes, and title-format errors keep the edit open without changing the draft. Apply writes the
complete draft with `SaveViewerSettings` before updating the corresponding runtime fields; a failed
write leaves live state untouched. The image-cache budget remains next-launch-only, so the UI does
not change the shared cache capacity while running. Automatically captured window/session geometry
and settings with existing menu commands are intentionally outside this editor.

Archive members use the existing filesystem-shaped path contract (`container.ext/member.ext`) so
navigation, sorting, recent-folder grouping, cache keys, and decoder APIs remain unchanged. The
browser labels and color-marks ZIP/CBZ/TAR/TGZ/7z/CB7/RAR containers and archive images without
retaining image payloads; Recents uses the same cancellable preview worker. ZIP catalogs retain
central-directory metadata only. TAR/TGZ catalogs stream member headers and skip payloads. Unencrypted
7z/CB7 catalogs use seekable libarchive input; encrypted 7z/CB7 catalogs use the optional SDK adapter
and retain member ordinal, normalized name, size, modification time, and per-entry encryption state. Header encryption
is recorded separately from encrypted data entries because it hides the entire catalog. Ordinary
unencrypted RAR catalogs remain on libarchive; the optional RAR backend inspects RAR metadata and is
used for encrypted RAR4/RAR5 catalogs and extraction. Cold
archive-directory listing runs in `ArchiveDirectoryLoader`; a newer request
cancels obsolete libarchive, 7-Zip, or RAR callback work at read/seek boundaries and generation-checks returned results. A
password-validation request holds paired source and CPU admission for the backing container and
propagates its cancellation context through catalog reads, the password probe, and bounded extraction.
It stays in metadata priority, records foreground interruptions at admission and archive checkpoints,
releases the pair, and retries the same current password request after visible image work clears; owner
replacement and shutdown wake the retry wait, and the request copy is cleared when the operation ends. A
selected ZIP member is read by index; TAR/TGZ/7z/RAR members are found by rescanning archive order. Gzip
streams are sequential, and solid 7z/RAR5 blocks can require decompressing earlier entries to reach a
later member. The libarchive path does not support solid RAR4 archives. The encrypted backend uses
sequential extraction for solid predecessors, but its application fixtures currently cover only
single-member encrypted archives. Multi-volume RAR sets and split members are not supported. In either backend, only
the selected member is copied, bounded to 128 MiB, into a short-lived
anonymous memory file. That output cap does not bound the codec's internal memory or CPU use. The
source archive is never modified and no persistent extraction directory is created. ZIP member
encryption is handled through libzip: the Open dialog owns password entry, while
`ArchivePasswordDialogModel` masks UTF-8 input. The SDL adapter handles Ctrl+V, Ctrl+Shift+V, and
Shift+Insert by passing clipboard UTF-8 through the same model and wiping SDL's temporary clipboard
buffer. `archive_source` checks credentials and keeps
accepted credentials in a process-only cache keyed by backing-file identity. Credentials are never
stored in settings or recent-file state. The 7z adapter supplies passwords through SDK callbacks and
extracts only through the same bounded memory-file path; it never invokes an external `7z` process.
The Rust RAR plugin exposes a fixed-width C ABI, catches panics before they can cross that
boundary, copies and zeroizes password buffers, and streams each extraction chunk directly into the
same bounded memory-file path. It never invokes a subprocess. The Open dialog marks hidden-header
`.7z`/`.rar` rows as encrypted after a locked result and prompts only when the user enters/unlocks
them. Previews use only an already cached credential and report a locked preview instead of opening
UI. Password validation tests the submitted candidate directly; successful header-encrypted catalogs
are invalidated when credentials are forgotten or cleared, so hidden names are not retained after
cache clearing. This integration covers encrypted RAR4/RAR5 data and header encryption. Multi-volume
sets and split members are unsupported; RAR7 is not yet covered by this application's fixture suite.
TAR/TGZ have no native password encryption. Archive links/devices and unsafe paths are omitted.
Filesystem-only actions are disabled or guarded for archive members, while image edits and saves
still use the ordinary in-memory image path. Future containers should add extension recognition
and list/read operations here rather than branching in the SDL viewer, recents, caches, or codecs.

Release Docker builds download the pinned 7-Zip 24.09 source archive and verify its SHA-256 before
building only `Format7zF` with `DISABLE_RAR=1`; they also install Rust 1.89.0 using a checksum-pinned
rustup-init and fetch the exact RAR source revision. AppImage and Ubuntu 24/26 `.deb` packages carry
both plugins, their license notices, wrapper source, and upstream source archives. Binary release
bundles use the same `lib/jpegview-linux/` layout next to the executable and include those notices
and sources. When binary packaging creates a fallback 7-Zip source archive inside that documentation
directory, it reuses the resulting file without copying it onto itself. Ordinary local builds select explicit unavailable-backend fallbacks unless
`SEVENZIP_SOURCE_ROOT` and/or `RAR_BACKEND_ROOT` are set.

Dockerfiles copy the small source-fetch helper set before downloading pinned 7-Zip, Rust, and RAR
inputs, then copy the full repository only after those cacheable layers. The AppImage tool download
also has a separate layer from APT installation, so source edits and tool pin changes do not force
unrelated package or pinned-source downloads when a persistent BuildKit cache is available.

Docker image downloads tolerate transient repository/CDN failures at each layer. Ubuntu 20 APT has
five acquisition retries and its source downloads allow eight retries; the shared 7-Zip/Rust
downloads also allow eight retries, and the pinned RAR Git fetch uses the retry-command helper.
GitHub Actions gives Ubuntu 20 image builds ten outer attempts (other Ubuntu images keep three),
with exponential delays capped at 60 seconds. BuildKit can reuse completed stages between those
attempts; persistent failures still fail the job.

Ubuntu 20's AOM/AVIF stage fetches libaom 3.2.0 from AOMedia's release bucket and libavif 0.9.3
from the Ubuntu archive mirror, avoiding the frequently failing Gitiles and GitHub archive endpoints.
Both archives are pinned by SHA-256 before extraction.

The Ubuntu 20 and 22 `highway-jxl` stages pin and verify the Highway, libjxl, and `skcms` archives
before extraction. The Ubuntu 20/22/24/26 AppImage stages pin and verify both `appimagetool` 1.9.1
and the type 2 runtime release 20251108. They set `APPIMAGETOOL_RUNTIME_FILE` to the verified local
runtime because appimagetool otherwise fetches the latest runtime while creating an artifact.

The Open dialog routes filesystem and generic archive directory listings through
`FileDialogDirectoryLoader`; archive password validation remains on `ArchiveDirectoryLoader`.
Viewer-list startup and folder transitions use `FileListScanWorker`, so even a sequential TGZ catalog
or a 7z/RAR catalog cannot block the SDL event thread. Listing generations replace older work, sorting
is prepared by the directory worker under shared CPU admission, with generation checks during name
preparation and sorting. Shutdown changes the worker predicate under its condition-variable mutex
before notifying and joining. Escape clears the listing and its dependent metadata, summary, and
preview requests. A Browse activation pressed while rows are loading is held until that listing is
applied; folder changes, tab switches, and dialog close clear the pending activation. Filtered
parameter-restore activation retains its selected row through listing application, and listing status
updates cannot replace an operation-owned confirmation message.
File-size and directory-summary completions are drained in bounded batches so a large Recents list or
a directory with many child folders cannot monopolize one UI update. The async result/cancellation
pattern was cross-checked against
the large-folder reports in [upstream issues #194](https://github.com/sylikc/jpegview/issues/194) and
[#263](https://github.com/sylikc/jpegview/issues/263), and the worker/result approach in
[Masir01/jpegview_up's `dev-up` FileList](https://github.com/Masir01/jpegview_up/blob/dev-up/src/JPEGView/FileList.cpp).
The directory worker also prepares archive-aware location text and verified archive-row format
labels. Recents source-descriptor completions prepare archive parent text with the matching path and
generation. Viewer snapshots borrow these strings; snapshot construction and row labeling do not
classify paths or stat archive candidates. This keeps rendering filesystem-free and lets an ordinary
directory named with an archive suffix retain its ordinary directory label.

The magnifying-glass lens is a temporary viewer interaction; its enablement resets each run while
its size and magnification are stored by `settings`. Its pure model owns those values, wheel
modifiers, and clipping math; the SDL adapter owns cursor visibility, image-area hit testing, and lens
painting. When an unmodified image has a lower-resolution renderer texture, Viewer asks the
display-image worker cache for a source-capped higher-resolution frame only while the lens is visible.
That optional request is ordered behind foreground and neighbor work, shares the existing byte
budget, and is canceled/released when no longer needed. The current renderer texture is always the
immediate fallback, and the higher-resolution SDL texture is uploaded, protected, evicted, and
destroyed on the renderer thread. Thus enabling the lens adds no decoding or resampling to ordinary
navigation and does not introduce a second cache budget.

At startup the composition root creates, paints, and maps the final SDL window before requesting the
initial `FileList` scan. The lazy `FileListScanWorker` constructs and sorts a complete replacement
off-thread; a directly named image can start decoding from a provisional one-image list while that
scan runs. Only the current, revision-matching result is moved into the active list on the main
thread. Renderer resources remain confined to that thread. Recent history is read after the startup
frame is shown and written once during normal cleanup, keeping history I/O out of the initial window
presentation and rapid navigation path. The file-dialog workers, viewer-list scanner, and low-priority
thumbnail-resampling worker start only when their first request arrives; the decoded-image and
display-preparation pools remain ready before the first image load so foreground rendering and
neighbor preparation are not delayed. `LoadCurrent` captures the outgoing file's exact viewport
snapshot when the path changes, restores a saved per-image snapshot only for an explicit Recents
open, and records the path only after decoding and presentation setup succeed. Ordinary navigation
uses the shared current mode and scale, even for a path with saved Recents state. Clipboard temporary
paths never become recent entries, while the
ordinary file dialog's Recents tab shows one MRU image per parent folder and reuses the cancellable
preview worker; separate Browse and Recents dialog models preserve each tab's filter and selection.
With no positional startup arguments, the viewer skips the initial image-list scan and keeps the
event loop alive with Browse open at the current working directory, even if that directory contains
supported images. If the sole explicit startup argument is a directory with no directly supported
images, it opens Browse at that directory instead; other empty startup cases retain the no-images
exit behavior.

The Recents dialog delegates row removal and restoration to `recent_files`, preserving the unique
per-parent MRU order. Viewer owns the transient LIFO undo stack and clears it when the dialog closes;
Delete and the Remove button are active only in Recents, while Ctrl+Z is handled only by the open
file dialog. Removing a row does not erase its separate per-image viewport or display-mode snapshots.
Font-aware file-dialog offsets, row and footer heights, tab placement, and minimum height are calculated
by `file_dialog_model`; the renderer and model tests use the same metrics so larger UI fonts cannot
drift between paint geometry and window sizing.

Double-page behavior is modeled by `double_page_model` and adapted by Viewer. The active FileList
entry remains the navigation anchor; a visible partner is a separate page texture prepared through
`display_image_cache` at the partner's current spread-slot size. Pairing uses only already-available
dimensions and only strict portrait neighbors (the first cover is single), so checking the mode does
not decode a neighbor on the event thread. A known landscape anchor resolves to single-page
presentation before its partner dimensions are queried, so a cold partner cannot suppress the
landscape image while interaction pauses discovery. Neighbor dimensions discovered by background
work are published to the Viewer thread before the layout is resolved. A cold JPEG partner gets a
header-only dimension request; a cold non-JPEG partner gets an active-spread decode while interaction
pauses neighbor work. `DoublePagePresentationModel`
tracks the exact final-size texture keys and suppresses the single-page fallback while dimensions or
either texture are pending. Once a spread is known, Viewer submits both page requests with one
`RequestBackgroundBatch` call; while that pair is pending, the renderer uploads up to two completed
page textures in one tick. The spread becomes visible only after both SDL textures exist, so a late
partner cannot shift a page that was already shown. The model records the first frame actually
presented, so held-key repeat cannot skip a spread between texture upload and its first draw. A failed
preparation/upload releases the single-page path instead of leaving the viewport waiting forever.
Later non-JPEG neighbor completions append display work without replacing the active spread batch;
deactivation waits for an already-publishing completion before clearing queued neighbors, and callbacks
from an obsolete prefetch batch are ignored after the Viewer replaces it.
Viewer tracks the exact cold partner source request. Replacing or retiring that partner removes queued
active-spread reads and sets the in-flight cancellation token, suppressing publication after a blocked
source operation returns; policy suspension preserves and rebinds the same partner request. If the
partner becomes the selected image, Viewer deactivates its old batch and retires that tracker before
submitting the current-image source-dimensions request. The cache request identity combines
`SourceKey` and the dimensions-only flag, matching the key used for coalescing; the current mailbox
then owns the completion. A subsequent partner replacement therefore cannot cancel the promoted
read, while a different outgoing partner still follows the normal cancellation path. The selected
source preparation state and mailbox use format-neutral geometry names; JPEG remains the current
reader for this path, while other formats continue through decoded-source preparation.
Up/Down rotates the current image as before while rotating the spread canvas and page placements as
a unit. The partner's matching orientation is prepared off the renderer thread; the already
transformed anchor texture counts as ready, but both pages remain hidden until the partner is ready.
Original page dimensions are retained for pairing after the anchor rotates to landscape, so toggling
double-page mode off and back on does not strand the rotated image in single-page presentation.
The virtual viewport canvas combines both aspect-preserving page slots; zoom, pan, the zoom navigator,
and magnifier hit testing use that canvas while crop selection remains in the anchor page's source
coordinates. SDL textures are still uploaded and destroyed on the renderer thread. A spread does not
create a composite pixel buffer or use the single-image transition effect. The D/J mode overrides are
stored beside, but independently from, per-file viewport snapshots so Recents can restore them without
changing the shared defaults in settings.

The recent-files database stores normalized absolute paths with byte-safe record encoding, so legal
newlines and non-UTF-8 filename bytes do not break its line-based format. Loading skips malformed
records, accepts only finite absolute and relative zoom values, and clamps finite values to the
viewport's supported zoom ranges. Version-3 viewport records carry both the source-pixel scale and
fit-relative factor; older records without the factor remain readable and default that factor to 1.
Recent-folder retention is capped at 100 rows and viewport snapshots at 256 paths; these
bounds are independent so files from older folder rows can still restore their last view. Double-page
mode snapshots have their own 256-path bound.

## Refactoring status

UI decomposition remains incremental. The current boundary keeps pure state and policy in their
existing model/controller modules, gives renderer-facing texture and drawing responsibilities
explicit owners, and leaves composition, event precedence, and presentation scheduling in `main.cpp`.
Viewer still contains substantial workflow orchestration and cache policy; future extractions should
move a cohesive responsibility with its state and lifecycle, rather than only wrapping an existing
method or moving SDL calls for their own sake. Each extraction should characterize observable
behavior first and add model and UI coverage appropriate to the boundary.
The retained-presentation UI smoke cases hold a selected source read while checking pixel identity
for an edited standalone image and a rotated transparent spread. The teardown case sends quit and
waits for the window to hide while the read barrier remains active, then releases the worker and
requires process exit within a bounded deadline. This exercises the renderer owner's worker-join path
without a fixed-delay race or an unbounded test wait.
   Rendering should remain last because pixel-level X11 smoke tests are its best safety net.

The image, viewport, playback, file-dialog, dialog-controller, context-menu, thumbnail cache,
external-command, font, image-information, and viewer-chrome extractions establish the intended
pattern: a small pure C++ object, thin SDL adapter methods in Viewer, focused core tests, then UI
smoke tests for integration. Worker threads belong behind model APIs (as with directory summaries),
while SDL windows, textures, cursors, process execution, and event translation remain owned by
platform adapters. File-dialog size/position, resize-grip hit testing, and preview-divider dragging
remain in the SDL Viewer adapter; the dialog dimensions and preview/list ratio persist through the
settings module. A proportional scrollbar reserves a narrow list gutter; its pure geometry and thumb
mapping live in `file_dialog_model`, while the adapter draws it, pages on track clicks, captures thumb
drags, and applies scroll offsets without changing keyboard selection. Wheel scroll deltas update the
model viewport independently from keyboard selection, then the adapter focuses the row under the
pointer. File-dialog preview workers derive their decode target from the pane's usable image area,
which reserves one shared footer row for the left-aligned filename and right-aligned image details,
and resolve/scale only the newest requested selection using
the thumbnail resampler's source-area antialiasing. A pane resize replaces the target-size request;
the generation check prevents stale work from replacing the current preview. Preview pixels remain
outside the persistent viewer caches. Viewer asks `RendererTextureOwner` to upload and destroy their
SDL texture; the file-dialog renderer only borrows it for drawing.
The same worker returns full source dimensions (including for reduced-DCT JPEG previews) and file
size; a separate replaceable file-size worker captures source descriptors for Browse and Recents rows
using archive central-directory/header metadata for virtual members. Ordinary Browse sizes are reused
from the directory-entry listing. For a nonempty image path, the preview worker
recaptures an invalid requested descriptor before decoding and publishes pixels only under a valid,
still-current source identity. Both reject stale generations, and neither adds image decoding to the
event thread.
Display pixels may be prepared on workers, but SDL texture upload and destruction stay on the
renderer thread because SDL renderer objects are not thread-safe. One configured retained large-image
budget covers decoded pixels, prepared display frames, and retained image textures. It does not cap
total RSS. Cache-owned active decoded/prepared allocations and CPU upload staging are reported in
separate categories. Standalone current and outgoing presentation textures have a separate working
charge and residency row; their nominal four-byte-per-pixel sizes are estimates, not measurements of
driver overhead or total GPU residency. Materialized `Image::bgra` buffers, processing copies, codec
workspaces, external renderer allocations, and independent thumbnail storage are outside that
accounting boundary. The current image stays displayable when the budget is zero or its frame is too
large to retain.

The selected source's decoded pixels move from retained-cache accounting to active working data while
the Viewer needs them for current-image or spread preparation. When that source leaves the active set,
the cache restores retained accounting only if capacity is available; otherwise it removes the cache
entry and keeps any still-live source pixels charged as working data until their final owner retires.

Each retained cache entry owns a move-only reservation. Reservations use shared control-block
identity for pixel allocations, so aliases under multiple keys count once. Removing an entry transfers
its reservation with the pixels to a shared-budget retirement coordinator. Exactly one worker waits
for the final alias and releases attached charges after destruction; cancellation in another cache or
a current-image handle cannot create another sole-owner waiter. Cache-owned active results refused by
retention remain charged as working data until their final alias retires. Before SDL copies prepared
pixels, the renderer removes the prepared cache entry and classifies its reservation as upload staging.
Texture admission gets its own retained reservation while that staging charge remains visible, so
temporary CPU-to-texture overlap is not mistaken for reclaimed CPU memory. Failed uploads release
their local texture reservation by scope exit.

Decoded and prepared entries, and SDL textures, keep hash lookup plus O(1) LRU-list iterators in
separate protection tiers. The active image and active spread stay pinned; immediate forward and
backward neighbors are evicted only after distant speculation. The renderer-thread admission policy
receives the incoming protection tier, requests at most one eligible victim per attempt across
decoded pixels, prepared frames, and image textures, and releases each owner lock before consulting
the next owner. Removing an aliased victim does not count as reclaimed capacity; deferred texture
uploads stay in a bounded queue and retry after the shared budget's retained-capacity revision advances.
Releases of temporary upload or active-working charges do not authorize another retained eviction.
Both active-spread texture keys remain explicit renderer pins while their pair is preparing or ready;
the active protection tier alone is insufficient because temporary working textures also pass through
cleanup paths that remove unpinned entries.
Decoded protection snapshots reconcile entries targeting the active tier before lower-tier changes,
because reclassification can release retained capacity needed by another entry in the same snapshot;
the original LRU order is preserved within both groups.
Pending and newly completed uploads share one priority plan and current work-class policy. Before
selected candidates attempt texture admission, every unselected completion kept for later upload has
its retained prepared-frame reservation transferred to temporary upload staging. The bounded pending
queue can then hold aliases without letting a lower-priority prepared frame consume retained capacity
while an active texture is admitted; a selected candidate that defers is staged in its admission
attempt before it enters the queue. Staging remains charged until the final pixel alias retires. Every
unclaimed completion is handed to the pending queue or worker retirement before the tick returns.
When navigation changes the selected source, staged uploads are retained only for that source and its
two closest planned neighbors. A matching pending frame is included in reuse planning, and selecting
it promotes the same staged pixels, private texture, and completed bands to the current selection
generation instead of restarting display preparation. Old selection generations are detached while
the source remains a neighbor, so a direction reversal can reuse the work safely.
An evicted frame can still have its reservation held by retirement while a completion aliases its
pixels. Staging may reclassify that single allocation only after every retained cache entry has
relinquished ownership; a retained entry under another key keeps the shared charge in retained
capacity. The allocation remains charged once across cache, retirement, and upload aliases.
The completion's effective priority and work class travel beside its prepared pixels through planning,
texture admission, and every deferred retry because later promotion can make payload metadata stale.
Texture destruction always remains on the SDL thread. Worker-side CPU admissions may evict only within their
own thread-safe cache; when shared capacity is held elsewhere they decline retention while still
delivering the active result. The configured limit therefore governs retained large-image caching,
not total RSS or required active display data.

Prepared frames are uploaded after the current frame is presented. Active spread frames take
priority and may advance together; each maintenance opportunity admits at most one speculative
image upload, even while an active spread is being prepared. Interaction or pending foreground
source work suppresses speculative uploads. Speculative image textures use the smaller of half the
configured shared cache budget and 256 MiB; this is an internal share of the existing limit, not a
second cache setting. Over-budget distant results are discarded, while nearer results may retire one
lower-priority texture and retry after its renderer reservation has returned.
When navigation demotes an incomplete active upload to speculative work, it rechecks this share.
Uploads backed by active-only temporary storage or too large for the remaining share are retired on
the renderer thread; their prepared pixels stay queued for ordinary speculative admission.

Image textures larger than 8 MiB upload through a private incomplete SDL texture in bands of at
most 4 MiB per maintenance opportunity. The prepared pixels and texture reservation stay owned by
the pending upload while bands advance. A texture becomes cache-visible and presentation-ready only
after every band and its final blend setup succeed. Source-generation replacement cancels the
incomplete upload; failed band or setup work follows the same rollback path. Small images retain a
single-call upload.

Obsolete image textures leave the cache map immediately but enter a renderer-thread retirement
queue. Outside active interaction, one queued image texture is destroyed per maintenance opportunity
after presentation. During interaction, maintenance stays quiet until four obsolete textures have
queued, then destroys at most one per opportunity so held navigation cannot defer GPU reclamation
indefinitely. Its shared cache reservation stays attached until `SDL_DestroyTexture` completes, so
capacity cannot be reused while the old renderer allocation still exists. Shutdown drains the queue
before destroying the renderer. `texture_upload` records full or banded update duration and bytes;
`texture_destroy` records renderer-thread texture-destruction duration separately. Display texture
residency snapshots include speculative bytes and their internal limit.

Expensive CPU-buffer destruction is handed back to the retirement worker, which keeps its active
strong owner until renderer-thread upload handles have released the pixels. Its shared retirement
state can outlive the cache while a valid pixel handle does, so cache destruction returns and the
worker performs final destruction after that handle releases.
Retirement workers block while their queues are empty and poll only while queued buffers still have
external owners; the thumbnail retirement thread starts on its first enqueue.
When the thumbnail panel is visible, completed display frames also feed one bounded,
very-low-priority thumbnail-resampling queue before their CPU pixels are retired. Reuse checks
the frame index, rotation, effective processing, and automatic correction on that frame's cache
key. Its pixels must yield the same fitted thumbnail dimensions as the intrinsic source.
File-backed
thumbnail requests use that same worker when no display frame is available, so independent thumbnail
reads, JPEG dimension lookup, decode, and resampling do not run on the event thread. The worker keeps
at most one request active and two queued requests; thumbnail results carry generation, file
list, source-key, and target-geometry identities for validation before retention or renderer-thread
upload. The `ThumbnailRepository` interface owns non-blocking lookup, storage, geometry invalidation,
and diagnostics for prepared thumbnail pixels. Viewer currently receives an
`InMemoryThumbnailRepository` from the repository factory; it retains generated BGRA pixels for the
active catalog, keyed by exact `SourceKey`, and clears them when required panel geometry changes.
When the repository accepts a completion's allocation, the completion releases its reference.
A duplicate allocation for an already stored key still goes to retirement. This keeps live catalog
entries out of the retirement worker's polling queue until eviction.
Sorting and navigation preserve those CPU pixels. Removed or replaced source identities are evicted
from the repository, and large buffers are handed to the thumbnail retirement worker before the SDL
thread drops its final repository reference. Any future persistent implementation must keep disk
reads and writes on workers and expose only non-blocking operations to Viewer.

The separate SDL texture map is renderer-thread owned and contains only the visible thumbnail rows,
one viewport of rows above and below, and any selected thumbnail preview pinned by an open delete
confirmation. `ThumbnailTextureWindowIndices` computes this bounded set from panel geometry; moving
the current row destroys textures outside the new set without evicting their CPU pixels. A revisit can
therefore upload directly from the in-memory repository without another source read, decode, or
resample. Upload failures keep the pixels available for retry. Cache diagnostics report retained
thumbnail pixel bytes/count separately from resident thumbnail texture bytes/count. This storage is
independent of the configured large-image cache budget and can approach 1 GiB for 15,000 default-size
thumbnails. This leaves renderer upload and display preparation ahead of thumbnail work. Static images backed by a
ready display texture defer full-pixel materialization until an edit, copy, save, or another
pixel-consuming operation actually needs it. When the visible histogram is enabled, display
preparation computes its grayscale spectrum from full-source processed pixels on the worker and
carries that compact result with the prepared frame and texture. File-backed JPEG requests use a
full-resolution decode in this optional mode to preserve histogram values; ordinary fitted-JPEG
requests retain reduced-DCT decoding. Painting does not materialize source pixels or rescan the image.
Edited images compute a replacement spectrum on a generation-keyed CPU worker only while the
histogram is requested. Each request retains immutable shared pixel storage; cancellation invalidates
the result generation without blocking the SDL thread, and final pixel ownership is released through
the worker retirement path. Stale source, document, frame, and processing results are discarded. The
overlay displays a loading or unavailable line while no matching result exists. Formatted information
lines and the complete clipped paint plan are cached by source/document state and window geometry;
pointer motion only recolors the cached histogram button. Pango measurement and text clipping remain
on the SDL thread and run only when that cache key changes.
For fitted JPEGs, header dimensions are cached by file size and modification time and workers decode
the smallest native libjpeg scale that covers the stable viewport. This makes renderer-ready textures,
rather than ~96 MiB source frames, the primary navigation cache for high-resolution photo folders.
JPEG headers and pixels use libjpeg's buffered stdio input. An in-place truncation can therefore
fail the read without faulting a stale file mapping. EXIF/comment
parsing reads only bounded JPEG header segments and stops before compressed scan data.
The speculative display window is conservatively sized from the shared byte budget and viewport area
(with a finite work cap), rather than using the decoded cache's fixed neighbor count.
Ordinary picture-level previews are processed by the display workers; full-resolution pixels are
processed only when save, copy, resize, transform, or another pixel-consuming operation requires
them. Rapid foreground preview requests coalesce queued obsolete adjustments, and an in-flight stale
foreground result cannot replace the latest one. The per-image parameter store is keyed by normalized
absolute filename and stores both the adjustment values and per-image automatic-correction state.
With keep-between-images enabled, current values take precedence; otherwise a saved entry is
restored. `image_processing` provides clamped ranges and identity defaults for the panel.
Unsharp-mask parameters are included in display request keys so changing its preview cannot reuse
stale prepared pixels.
When Save processed overwrites the selected source, including through a symlink alias, the
output-preparation worker also materializes the lazy document's source and processed presentation
pixels before the file worker publishes them. The file worker resolves the destination again,
following directory symlinks before interpreting parent components. If a changed symlink turns
an in-place save into a copy or a copy into an in-place save, the worker rejects it before
encoding. After a successful in-place save, Viewer refreshes the file-list descriptor and
thumbnail catalog, rebinds the retained document to the new source identity, and keeps its correction
base. This preserves the image on screen and lets later edits use the current document without pairing
old pixels with a stale source key or applying the active picture-level preset twice. For animated
sources, playback remains paused through publication; a successful in-place save keeps the captured
frame and stops playback, while a failed save resumes it. Ordinary `LoadCurrent` clears the detached
state. While the image is detached, source-coordinate lossless JPEG crop is unavailable because it
operates on the refreshed source; reloading restores that operation.

Crop selection remains in source-image coordinates while the SDL adapter maps pointer gestures and
the dotted/handled overlay through the current viewport destination. Crop and copy actions first
materialize the full-resolution processed image, then extract only the selected region instead of
copying a second full-size source buffer; destructive crop updates both the cropped correction
base and its reprocessed display image as one operation, and flattening an animation is explicit.
The release-action model gives Shift-zoom precedence over the optional copy-on-release setting;
the Viewer captures the selected bounds through the existing copy workflow before clearing a new
selection.
Lossless JPEG crop reads sampling factors from the JPEG header, aligns the source selection to the
corresponding MCU grid, and delegates the crop to `jpegtran` through a direct argv plan. Fixed crop
size and custom aspect choices are user settings; fixed-size editor layout and rendering are owned by
the SDL composition root, with text and validation transitions in `crop_size_dialog_model`. Applying
a crop updates the current logical image dimensions, while copying a
selection leaves the viewed image unchanged. Lossless output is staged beside its destination for an
atomic rename and adopts the existing file's mode or the normal umask-derived mode for a new file.

The zoom navigator is a transient renderer overlay: when the image exceeds the viewport, hovering
its upper-right hotspot, zooming, or panning reveals a miniature of the current renderer-ready image
and a rectangle marking the visible source region. The SDL adapter owns hit testing, capture, cursor,
and drawing; `zoom_navigator_model` owns only the geometry and pointer-to-pan math. The overlay reuses
the current image texture, so it does not schedule another decode, resize, or cache entry. Click and
drag pans are clamped by `Viewport::ClampToView` so they cannot expose empty space beyond the image.
The user-visible toggle is persisted through `settings`.

Fit-relative zoom arithmetic and navigation snapshots belong to `viewport`; the Viewer passes the
current virtual image/window geometry and renders its formatted readout as a short-lived SDL overlay.
That indicator uses the same viewport state as presets and steps, reports both fit-relative and
source-pixel percentages when they differ, and does not decode, resize, or retain image data.

## Build version metadata

`version.sh` resolves the nearest reachable semantic-version Git tag and adds commit-distance and
working-tree metadata for development builds. Make uses the existing build-info writer to update a
generated header only when the resolved or explicitly overridden `VERSION` changes. That header is
forced into the application entrypoint object alone, so a version change recompiles that object and
relinks the executable without rebuilding unrelated modules. The executable uses that single value
for `--version` and the About panel. AppImage and Debian packaging scripts receive the same version;
the AppImage desktop entry's `X-AppImage-Version` and Debian control metadata use it as well.
GitHub Actions fetches tag history before resolving the value. Docker build contexts omit `.git`, so
workflows and documented Docker invocations resolve the version on the host and pass it into the
container. Avoid independent version literals in build, package, and executable metadata.

## Incremental build and test graph

`linux/Makefile` owns one `CORE_CPP_SOURCES` list for platform-independent code and a separate
`SDL_ADAPTER_CPP_SOURCES` list for renderer and icon adapters. The application adds `src/main.cpp`;
the test executable adds its own entrypoint and seven subsystem test translation units. App and test
objects live under `build/obj/app` and `build/obj/tests`. Each compile emits a compiler-generated
`.d` file with transitive project-header dependencies; changing a header rebuilds only its users.
Generated icon data is an explicit prerequisite of both icon objects.

`build-package-binary.sh` resolves the caller's build directory before invoking Make for
Docker binary mode and the AppImage and Debian packaging scripts.
When the build directory contains whitespace it creates a temporary symlink so GNU Make receives
one target name per file. AppImage assembly reads resolved library paths from `ldd` one line at a
time. Debian dependency discovery passes each executable or plugin path as a separate argument.

Compile and link configuration stamps record the effective compiler, flags, optional codec setup,
backend selection, and link libraries. Their recipes compare new contents before replacing the stamp,
so unchanged configuration leaves object timestamps intact while a changed configuration invalidates
the appropriate objects or executable. Optional backend plugin stamps include the selected source
root and discovered input file list, including nested Rust sources. This prevents changing backend
roots or adding plugin inputs from silently reusing an older plugin. Sanitizer builds use a separate
`BUILD_DIR` through `SANITIZER_BUILD_DIR`, so instrumented and ordinary objects cannot mix.

`tests/test_main.cpp` runs every registered case by default and preserves the stable test-name strings
when cases are grouped into `source_navigation`, `work_admission`, `codec_display`, `image_cache`,
`image_operations`, `image_transform_geometry`, `image_transform_pixels`, `viewer_models`, and
`dialogs_sessions`. The `viewer_models` suite covers free-rotation parameter bounds, revision changes,
session replacement, and apply/failure transitions. `--suite` and `--filter` select focused cases for
local iteration. `make test` always runs the complete suite and its performance-trace validation.
`make test-perf` is opt-in and measures synthetic 4000x2500 BGRA image processing and resizing. It
reports timings and deterministic pixel checksums without hardware-dependent thresholds; it is not a
substitute for a real photo-directory and renderer benchmark.

Published AppImages receive `APPIMAGE_UPDATE_INFORMATION` from `release-assets.sh`; local and
branch-build AppImages omit it unless explicitly requested. Each Ubuntu release uses AppImage's
`gh-releases-zsync` transport with a `latest` release selector and a platform-specific `.zsync`
filename wildcard. `appimagetool -u` embeds that value and generates a sidecar. Release packaging
uses the final versioned filename in a fresh staging directory because `zsyncmake` writes its
sidecar into its current working directory. Packaging moves the image and matching sidecar into the
output directory after verifying both exist. Both assets are uploaded and checksummed together.
The Ubuntu AppImage Docker images install the standard-repository `zsync`
package to provide `zsyncmake`; package creation fails if requested update metadata does not produce
the sidecar. The Ubuntu 20 release job also publishes a byte-for-byte
copy as `JPEGView-x86_64.AppImage`, the stable compatibility download alias. The release workflow
requires that Ubuntu 20 job to complete before building or publishing the Ubuntu 22/24/26 variants;
the latter are supplementary assets, not substitutes when the lowest-glibc artifact failed. The
Ubuntu 20 build is the supported glibc baseline (2.31); glibc remains a host-provided base library
and is intentionally not bundled into the AppImage.

`package-appimage.sh` owns AppDir assembly and includes the AppRun launcher, root desktop entry,
`.DirIcon`, and `usr/share/metainfo` AppStream metadata. It installs PangoFT2 under the
`libpangoft2-1.0.so.0` name opened by `system_font`, even when the selected library has a
fully versioned filename. It runs `desktop-file-validate` and
`appstreamcli validate-tree --no-net` when those tools are installed; the Ubuntu AppImage build
images provide both from their normal repositories. `release-assets.sh` verifies that the produced
image can show help with Docker networking disabled and invokes `tests/appimage_x11_smoke.sh` in
the same network-isolated container to ensure the packaged app creates its JPEGView window on X11.
The smoke script uses Xvfb and checks for the visible window title; AppImageHub still performs its
own end-to-end screenshot and compatibility review. Since each release also carries supplementary
newer-Ubuntu AppImages, the catalog's one-line `data/` entry should link directly to the stable
`JPEGView-x86_64.AppImage` baseline asset instead of asking the catalog to choose between variants.
