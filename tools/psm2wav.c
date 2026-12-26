/*
 * psm2wav -- offline PSM module renderer for the Jazz Jackrabbit 3DO port.
 *
 * Pinned libxmp 4.7.2 renders the first sequence pass to 44100 Hz stereo
 * signed16 WAV. musenc.py audits the original OPLH restart before packing
 * MUS3. This target rendering policy is not MASI/Sound Blaster emulation.
 *
 * Build: tools/Makefile. Usage: psm2wav input.PSM output.wav [maxSeconds]
 */
// Owns the host renderer context and checked, complete-loop WAV output.

#include <xmp.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RENDER_VERSION "4.7.2"

enum
  {
    DEFAULT_RATE_HZ = 44100,
    MAX_SECONDS = 600,
    PCM_CHANNELS = 2,
    PCM_SAMPLE_BYTES = 2,
    PCM_FRAME_BYTES = (PCM_CHANNELS * PCM_SAMPLE_BYTES),
    RENDER_FORMAT_FLAGS = 0,
    WAV_HEADER_BYTES = 44
  };

static
void
_write_u32le(unsigned char *bytes_, uint32_t value_)
{
  bytes_[0] = (unsigned char)(value_ & 0xffU);
  bytes_[1] = (unsigned char)((value_ >> 8) & 0xffU);
  bytes_[2] = (unsigned char)((value_ >> 16) & 0xffU);
  bytes_[3] = (unsigned char)((value_ >> 24) & 0xffU);
}


static
void
_write_u16le(unsigned char *bytes_, unsigned value_)
{
  bytes_[0] = (unsigned char)(value_ & 0xffU);
  bytes_[1] = (unsigned char)((value_ >> 8) & 0xffU);
}


static
int
_write_wav_header(FILE *file_, uint32_t payload_bytes_)
{
  unsigned char header[WAV_HEADER_BYTES];

  memcpy(header, "RIFF", 4);
  _write_u32le((header + 4), (payload_bytes_ + 36U));
  memcpy((header + 8), "WAVEfmt ", 8);
  _write_u32le((header + 16), 16);
  _write_u16le((header + 20), 1);
  _write_u16le((header + 22), PCM_CHANNELS);
  _write_u32le((header + 24), DEFAULT_RATE_HZ);
  _write_u32le((header + 28), (DEFAULT_RATE_HZ * PCM_FRAME_BYTES));
  _write_u16le((header + 32), PCM_FRAME_BYTES);
  _write_u16le((header + 34), 16);
  memcpy((header + 36), "data", 4);
  _write_u32le((header + 40), payload_bytes_);
  return (fwrite(header, 1, sizeof(header), file_) == sizeof(header)) ? 0 : -1;
}


static
int
_render_loop(xmp_context context_, FILE *file_, long max_bytes_, long *payload_bytes_)
{
  struct xmp_frame_info frame;
  int result = -1;

  // Zero format flags select signed16, native-endian, interleaved stereo.
  if(xmp_start_player(context_, DEFAULT_RATE_HZ, RENDER_FORMAT_FLAGS) != 0)
    return -1;

  printf("interpolation=%d amplification=%d volume=%d dsp=%d\n",
         xmp_get_player(context_, XMP_PLAYER_INTERP),
         xmp_get_player(context_, XMP_PLAYER_AMP),
         xmp_get_player(context_, XMP_PLAYER_VOLUME),
         xmp_get_player(context_, XMP_PLAYER_DSP));
  *payload_bytes_ = 0;
  while(*payload_bytes_ < max_bytes_)
    {
      if(xmp_play_frame(context_) != 0)
        break;

      xmp_get_frame_info(context_, &frame);
      // The loop-count frame already belongs to pass two; never emit it.
      if(frame.loop_count > 0)
        {
          result = (*payload_bytes_ > 0) ? 0 : -1;
          break;
        }

      if((frame.buffer_size <= 0) || ((frame.buffer_size % PCM_FRAME_BYTES) != 0) ||
         ((long)frame.buffer_size > (max_bytes_ - *payload_bytes_)) ||
         (fwrite(frame.buffer, 1, (size_t)frame.buffer_size, file_) !=
          (size_t)frame.buffer_size))
        break;

      *payload_bytes_ += (long)frame.buffer_size;
    }

  xmp_end_player(context_);
  return result;
}


int
main(int argc_, char **argv_)
{
  struct xmp_module_info module;
  xmp_context context;
  FILE *file;
  long payload_bytes = 0;
  long max_bytes;
  int max_seconds;
  int result = 1;
  uint16_t endian_probe = 1;

  if((argc_ < 3) || (argc_ > 4))
    {
      fprintf(stderr, "usage: %s input.PSM output.wav [maxSeconds=%d]\n", argv_[0], MAX_SECONDS);
      return 1;
    }

  max_seconds = (argc_ > 3) ? atoi(argv_[3]) : MAX_SECONDS;
  if((max_seconds <= 0) || (max_seconds > MAX_SECONDS))
    {
      fprintf(stderr, "maxSeconds must be in 1..%d\n", MAX_SECONDS);
      return 1;
    }

  // libxmp returns native-endian PCM. The pinned host pipeline is little-endian;
  // reject another host rather than silently labelling big-endian samples WAV.
  if((*(const unsigned char *)&endian_probe != 1) ||
     (strcmp(xmp_version, RENDER_VERSION) != 0) ||
     (strcmp(XMP_VERSION, RENDER_VERSION) != 0))
    {
      fprintf(stderr, "psm2wav requires pinned libxmp 4.7.2 on a little-endian host\n");
      return 1;
    }

  max_bytes = (((long)max_seconds * DEFAULT_RATE_HZ) * PCM_FRAME_BYTES);
  context = xmp_create_context();
  if(context == NULL)
    return 1;

  if(xmp_load_module(context, argv_[1]) != 0)
    {
      fprintf(stderr, "cannot load %s\n", argv_[1]);
      xmp_free_context(context);
      return 1;
    }

  xmp_get_module_info(context, &module);
  printf("%s: \"%s\" len=%d seqs=%d chn=%d\n",
         argv_[1],
         module.mod->name,
         module.mod->len,
         module.num_sequences,
         module.mod->chn);
  printf("renderer=libxmp-%s channels=%d format_flags=%d "
         "policy=44100Hz-stereo-signed16-first-pass\n",
         xmp_version,
         PCM_CHANNELS,
         RENDER_FORMAT_FLAGS);
  file = NULL;
  if((module.num_sequences != 1) || (module.mod->rst != 0))
    {
      fprintf(stderr, "MUS3 requires one sequence restarting at order zero\n");
      goto cleanup;
    }

  file = fopen(argv_[2], "wb");
  if(file == NULL)
    {
      fprintf(stderr, "cannot create %s\n", argv_[2]);
      goto cleanup;
    }

  if((_write_wav_header(file, 0) < 0) ||
     (_render_loop(context, file, max_bytes, &payload_bytes) < 0) ||
     (fseek(file, 0, SEEK_SET) != 0) ||
     (_write_wav_header(file, (uint32_t)payload_bytes) < 0))
    {
      fprintf(stderr, "%s: incomplete loop within %d seconds or output failed\n",
              argv_[1], max_seconds);
      goto cleanup;
    }

  result = 0;
  // Context, loaded module and output file have interdependent partial ownership.
cleanup:
  if(file != NULL)
    {
      if(fclose(file) != 0)
        result = 1;
      if(result != 0)
        remove(argv_[2]);
    }

  xmp_release_module(context);
  xmp_free_context(context);
  if(result == 0)
    printf("%s: %ld frames, %ld bytes, %.2f s\n",
           argv_[2],
           (payload_bytes / PCM_FRAME_BYTES),
           payload_bytes,
           (((double)payload_bytes / PCM_FRAME_BYTES) / DEFAULT_RATE_HZ));

  return result;
}
