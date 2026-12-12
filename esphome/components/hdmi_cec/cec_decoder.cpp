#include "cec_decoder.h"

#if defined(USE_HDMI_CEC_DECODER) && defined(ESPHOME_LOG_HAS_DEBUG)

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <iterator>

#include "esphome/core/progmem.h"

namespace esphome::hdmi_cec {

using OpcodeDef = Decoder::OpcodeDef;

// Sorted by opcode; OPCODE_NAMES has the name at the same position
static const OpcodeDef OPCODE_DEFS[] PROGMEM = {
    {OPCODE_FEATURE_ABORT, {Decoder::FEATURE_OPCODE, Decoder::ABORT_REASON}},
    {OPCODE_IMAGE_VIEW_ON, {}},
    {OPCODE_TUNER_STEP_INCREMENT, {}},
    {OPCODE_TUNER_STEP_DECREMENT, {}},
    {OPCODE_TUNER_DEVICE_STATUS, {Decoder::UNDECODED}},
    {OPCODE_GIVE_TUNER_DEVICE_STATUS, {Decoder::UNDECODED}},
    {OPCODE_RECORD_ON, {Decoder::UNDECODED}},
    {OPCODE_RECORD_STATUS, {Decoder::UNDECODED}},
    {OPCODE_RECORD_OFF, {}},
    {OPCODE_TEXT_VIEW_ON, {}},
    {OPCODE_RECORD_TV_SCREEN, {}},
    {OPCODE_GIVE_DECK_STATUS, {Decoder::UNDECODED}},
    {OPCODE_DECK_STATUS, {Decoder::UNDECODED}},
    {OPCODE_SET_MENU_LANGUAGE, {Decoder::UNDECODED}},
    {OPCODE_CLEAR_ANALOG_TIMER, {Decoder::UNDECODED}},
    {OPCODE_SET_ANALOG_TIMER, {Decoder::UNDECODED}},
    {OPCODE_TIMER_STATUS, {Decoder::UNDECODED}},
    {OPCODE_STANDBY, {}},
    {OPCODE_PLAY, {Decoder::UNDECODED}},
    {OPCODE_DECK_CONTROL, {Decoder::UNDECODED}},
    {OPCODE_TIMER_CLEARED_STATUS, {Decoder::UNDECODED}},
    {OPCODE_USER_CONTROL_PRESSED, {Decoder::UI_COMMAND}},
    {OPCODE_USER_CONTROL_RELEASED, {}},
    {OPCODE_GIVE_OSD_NAME, {}},
    {OPCODE_SET_OSD_NAME, {Decoder::TEXT}},
    {OPCODE_SET_OSD_STRING, {Decoder::DISPLAY_CONTROL, Decoder::TEXT}},
    {OPCODE_SET_TIMER_PROGRAM_TITLE, {Decoder::UNDECODED}},
    {OPCODE_SYSTEM_AUDIO_MODE_REQUEST, {Decoder::OPTIONAL_PHYSICAL_ADDRESS}},
    {OPCODE_GIVE_AUDIO_STATUS, {}},
    {OPCODE_SET_SYSTEM_AUDIO_MODE, {Decoder::SYSTEM_AUDIO_STATUS}},
    {OPCODE_REPORT_AUDIO_STATUS, {Decoder::AUDIO_STATUS}},
    {OPCODE_GIVE_SYSTEM_AUDIO_MODE_STATUS, {}},
    {OPCODE_SYSTEM_AUDIO_MODE_STATUS, {Decoder::SYSTEM_AUDIO_STATUS}},
    {OPCODE_ROUTING_CHANGE, {Decoder::PHYSICAL_ADDRESS, Decoder::PHYSICAL_ADDRESS}},
    {OPCODE_ROUTING_INFORMATION, {Decoder::PHYSICAL_ADDRESS}},
    {OPCODE_ACTIVE_SOURCE, {Decoder::PHYSICAL_ADDRESS}},
    {OPCODE_GIVE_PHYSICAL_ADDRESS, {}},
    {OPCODE_REPORT_PHYSICAL_ADDRESS, {Decoder::PHYSICAL_ADDRESS, Decoder::DEVICE_TYPE}},
    {OPCODE_REQUEST_ACTIVE_SOURCE, {}},
    {OPCODE_SET_STREAM_PATH, {Decoder::PHYSICAL_ADDRESS}},
    {OPCODE_DEVICE_VENDOR_ID, {Decoder::VENDOR_ID}},
    {OPCODE_VENDOR_COMMAND, {Decoder::UNDECODED}},
    {OPCODE_VENDOR_REMOTE_BUTTON_DOWN, {Decoder::UNDECODED}},
    {OPCODE_VENDOR_REMOTE_BUTTON_UP, {}},
    {OPCODE_GIVE_DEVICE_VENDOR_ID, {}},
    {OPCODE_MENU_REQUEST, {Decoder::UNDECODED}},
    {OPCODE_MENU_STATUS, {Decoder::UNDECODED}},
    {OPCODE_GIVE_DEVICE_POWER_STATUS, {}},
    {OPCODE_REPORT_POWER_STATUS, {Decoder::POWER_STATUS}},
    {OPCODE_GET_MENU_LANGUAGE, {}},
    {OPCODE_SELECT_ANALOGUE_SERVICE, {Decoder::UNDECODED}},
    {OPCODE_SELECT_DIGITAL_SERVICE, {Decoder::UNDECODED}},
    {OPCODE_SET_DIGITAL_TIMER, {Decoder::UNDECODED}},
    {OPCODE_CLEAR_DIGITAL_TIMER, {Decoder::UNDECODED}},
    {OPCODE_SET_AUDIO_RATE, {Decoder::UNDECODED}},
    {OPCODE_INACTIVE_SOURCE, {Decoder::PHYSICAL_ADDRESS}},
    {OPCODE_CEC_VERSION, {Decoder::CEC_VERSION}},
    {OPCODE_GET_CEC_VERSION, {}},
    {OPCODE_VENDOR_COMMAND_WITH_ID, {Decoder::VENDOR_ID, Decoder::UNDECODED}},
    {OPCODE_CLEAR_EXTERNAL_TIMER, {Decoder::UNDECODED}},
    {OPCODE_SET_EXTERNAL_TIMER, {Decoder::UNDECODED}},
    {OPCODE_REPORT_SHORT_AUDIO_DESCRIPTOR, {Decoder::SHORT_AUDIO_DESCRIPTOR}},
    {OPCODE_REQUEST_SHORT_AUDIO_DESCRIPTOR, {Decoder::AUDIO_FORMAT}},
    {OPCODE_INITIATE_ARC, {}},
    {OPCODE_REPORT_ARC_INITIATED, {}},
    {OPCODE_REPORT_ARC_TERMINATED, {}},
    {OPCODE_REQUEST_ARC_INITIATION, {}},
    {OPCODE_REQUEST_ARC_TERMINATION, {}},
    {OPCODE_TERMINATE_ARC, {}},
    {OPCODE_CDC_MESSAGE, {}},
    {OPCODE_ABORT, {}},
};

PROGMEM_STRING_TABLE(OpcodeNames, "Feature Abort", "Image View On", "Tuner Step Increment", "Tuner Step Decrement",
                     "Tuner Device Status", "Give Tuner Device Status", "Record On", "Record Status", "Record Off",
                     "Text View On", "Record TV Screen", "Give Deck Status", "Deck Status", "Set Menu Language",
                     "Clear Analogue Timer", "Set Analogue Timer", "Timer Status", "Standby", "Play", "Deck Control",
                     "Timer Cleared Status", "User Control Pressed", "User Control Released", "Give OSD Name",
                     "Set OSD Name", "Set OSD String", "Set Timer Program Title", "System Audio Mode Request",
                     "Give Audio Status", "Set System Audio Mode", "Report Audio Status",
                     "Give System Audio Mode Status", "System Audio Mode Status", "Routing Change",
                     "Routing Information", "Active Source", "Give Physical Address", "Report Physical Address",
                     "Request Active Source", "Set Stream Path", "Device Vendor ID", "Vendor Command",
                     "Vendor Remote Button Down", "Vendor Remote Button Up", "Give Device Vendor ID", "Menu Request",
                     "Menu Status", "Give Device Power Status", "Report Power Status", "Get Menu Language",
                     "Select Analogue Service", "Select Digital Service", "Set Digital Timer", "Clear Digital Timer",
                     "Set Audio Rate", "Inactive Source", "CEC Version", "Get CEC Version", "Vendor Command With ID",
                     "Clear External Timer", "Set External Timer", "Report Short Audio Descriptor",
                     "Request Short Audio Descriptor", "Initiate ARC", "Report ARC Initiated", "Report ARC Terminated",
                     "Request ARC Initiation", "Request ARC Termination", "Terminate ARC", "CDC Message", "Abort", "?");
static_assert(OpcodeNames::COUNT == std::size(OPCODE_DEFS) + 1);

// Sorted; VendorNames has the name at the same position
static const uint32_t VENDOR_IDS[] PROGMEM = {
    0x000039, 0x0000F0, 0x0005CD, 0x000678, 0x000982, 0x0009B0, 0x000CB8, 0x000CE7, 0x0010FA, 0x001582,
    0x001950, 0x001A11, 0x0020C7, 0x002467, 0x008045, 0x00903E, 0x009053, 0x00A0DE, 0x00D0D5, 0x00E036,
    0x00E091, 0x08001F, 0x080046, 0x18C086, 0x534850, 0x6B746D, 0x8065E9, 0x9C645E,
};
PROGMEM_STRING_TABLE(VendorNames, "Toshiba", "Samsung", "Denon", "Marantz", "Loewe", "Onkyo", "Medion", "Toshiba",
                     "Apple", "Pulse Eight", "Harman Kardon", "Google", "Akai", "AOC", "Panasonic", "Philips", "Daewoo",
                     "Yamaha", "Grundig", "Pioneer", "LG", "Sharp", "Sony", "Broadcom", "Sharp", "Vizio", "Benq",
                     "Harman Kardon");
static_assert(VendorNames::COUNT == std::size(VENDOR_IDS));

// The last entry is broadcast
PROGMEM_STRING_TABLE(AddressNames, "TV", "RecordingDev1", "RecordingDev2", "Tuner1", "PlaybackDev1", "AudioSystem",
                     "Tuner2", "Tuner3", "PlaybackDev2", "RecordingDev3", "Tuner4", "PlaybackDev3", "Reserved",
                     "Reserved", "SpecificUse", "Unregistered", "All");
PROGMEM_STRING_TABLE(AbortReasons, "Unrecognized opcode", "Not in correct mode to respond", "Cannot provide source",
                     "Invalid operand", "Refused", "Unable to determine", "?");
// Short audio descriptor formats, as in EDID
PROGMEM_STRING_TABLE(AudioFormats, "reserved", "LPCM", "AC3", "MPEG-1", "MP3", "MPEG-2", "AAC", "DTS", "ATRAC", "DSD",
                     "DD+", "DTS-HD", "MAT/Dolby TrueHD", "DST Audio", "WMA Pro", "Extension?", "?");
// Sample rates in kHz, one per bit; bit 7 is reserved
PROGMEM_STRING_TABLE(SampleRates, "32", "44.1", "48", "88.2", "96", "176.4", "192");
PROGMEM_STRING_TABLE(CecVersions, "1.1", "1.2", "1.2a", "1.3", "1.3a", "1.4", "2.0", "2.x", "2.x", "?");
PROGMEM_STRING_TABLE(DeviceTypes, "TV", "Recording Device", "Reserved", "Tuner", "Playback Device", "Audio System",
                     "CEC Switch", "Video Processor", "?");
PROGMEM_STRING_TABLE(DisplayControls, "Default time", "Until cleared", "Clear previous", "Reserved");
PROGMEM_STRING_TABLE(PowerStatuses, "On", "Standby", "Standby->On", "On->Standby", "?");
PROGMEM_STRING_TABLE(SystemAudioStatuses, "Off", "On", "?");
// UI command codes 0x00 to 0x76 of HDMI 1.4 CEC; the last entry is every code above
PROGMEM_STRING_TABLE(
    UiCommands,
    /* 0x00 */ "Select", "Up", "Down", "Left", "Right", "Right-Up", "Right-Down", "Left-Up",
    /* 0x08 */ "Left-Down", "Root Menu", "Setup Menu", "Contents Menu", "Favorite Menu", "Exit", "Reserved", "Reserved",
    /* 0x10 */ "Media Top Menu", "Media Context-sensitive Menu", "Reserved", "Reserved", "Reserved", "Reserved",
    "Reserved", "Reserved",
    /* 0x18 */ "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Number Entry Mode", "11", "12",
    /* 0x20 */ "0", "1", "2", "3", "4", "5", "6", "7",
    /* 0x28 */ "8", "9", "Dot", "Enter", "Clear", "Reserved", "Reserved", "Next Favorite",
    /* 0x30 */ "Channel Up", "Channel Down", "Previous Channel", "Sound Select", "Input Select", "Display Information",
    "Help", "Page Up",
    /* 0x38 */ "Page Down", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    /* 0x40 */ "Power", "Volume Up", "Volume Down", "Mute", "Play", "Stop", "Pause", "Record",
    /* 0x48 */ "Rewind", "Fast forward", "Eject", "Forward", "Backward", "Stop-Record", "Pause-Record", "Reserved",
    /* 0x50 */ "Angle", "Sub picture", "Video on Demand", "Electronic Program Guide", "Timer Programming",
    "Initial Configuration", "Select Broadcast Type", "Select Sound Presentation",
    /* 0x58 */ "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    /* 0x60 */ "Play Function", "Pause-Play Function", "Record Function", "Pause-Record Function", "Stop Function",
    "Mute Function", "Restore Volume Function", "Tune Function",
    /* 0x68 */ "Select Media Function", "Select A/V Input Function", "Select Audio Input Function",
    "Power Toggle Function", "Power Off Function", "Power On Function", "Reserved", "Reserved",
    /* 0x70 */ "Reserved", "F1 (Blue)", "F2 (Red)", "F3 (Green)", "F4 (Yellow)", "F5", "Data", "Reserved");
static_assert(UiCommands::COUNT == 0x78);

// The longest short audio descriptor: "[MAT/Dolby TrueHD 8ch 32/44.1/48/88.2/96/176.4/192kHz]"; LPCM adds
// " 16/20/24b" to a 4 character name. SampleRates::BLOB_SIZE - 1 is every rate with a '/' between them.
static constexpr size_t SHORT_AUDIO_DESCRIPTOR_LENGTH =
    std::max<size_t>(AudioFormats::MAX_LENGTH, 4 + 10) + 4 + 1 + (SampleRates::BLOB_SIZE - 1) + 3 + 2;
// A frame has 14 operand bytes at most, so 4 descriptors; the address names, " to ", " <" and ">" come first
static_assert(2 * AddressNames::MAX_LENGTH + 4 + 2 + OpcodeNames::MAX_LENGTH + 1 + 4 * SHORT_AUDIO_DESCRIPTOR_LENGTH <=
              Frame::DECODED_TEXT_LENGTH);
// The next longest operands, those of Feature Abort, fit in the same room
static_assert(OpcodeNames::MAX_LENGTH + AbortReasons::MAX_LENGTH + 4 <= 4 * SHORT_AUDIO_DESCRIPTOR_LENGTH);

/// The position of key in a sorted table of N keys, or N when it is not there
template<size_t N, typename F> static size_t find_sorted(uint32_t key, F key_at) {
  size_t low = 0;
  size_t high = N;
  while (low < high) {
    const size_t mid = low + (high - low) / 2;
    const uint32_t mid_key = key_at(mid);
    if (mid_key < key) {
      low = mid + 1;
    } else if (mid_key > key) {
      high = mid;
    } else {
      return mid;
    }
  }
  return N;
}

static size_t find_opcode(uint8_t opcode) {
  return find_sorted<std::size(OPCODE_DEFS)>(opcode,
                                             [](size_t i) { return progmem_read_byte(&OPCODE_DEFS[i].opcode); });
}

void Decoder::append_name_(ProgmemStr name) {
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_, reinterpret_cast<const char *>(name));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

void Decoder::append_physical_address_() {
  const uint8_t high = this->frame_.bytes()[this->offset_];
  const uint8_t low = this->frame_.bytes()[this->offset_ + 1];
  this->offset_ += 2;
  this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[%X.%X.%X.%X]", high_nibble(high),
                                 low_nibble(high), high_nibble(low), low_nibble(low));
}

void Decoder::append_short_audio_descriptor_() {
  const auto bytes = this->frame_.bytes();
  const uint8_t format = (bytes[this->offset_] >> 3) & 0x0F;
  const uint8_t channels = (bytes[this->offset_] & 0x07) + 1;
  const uint8_t rates = bytes[this->offset_ + 1] & 0x7F;
  const uint8_t widths = bytes[this->offset_ + 2] & 0x07;
  this->offset_ += 3;

  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                reinterpret_cast<const char *>(AudioFormats::get_progmem_str(format)));
  this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, " %uch", static_cast<unsigned>(channels));
  if (rates != 0) {
    char separator = ' ';
    for (uint8_t bit = 0; bit < SampleRates::COUNT; bit++) {
      if (rates & (1 << bit)) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "%c", separator);
        this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                      reinterpret_cast<const char *>(SampleRates::get_progmem_str(bit)));
        separator = '/';
      }
    }
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "kHz");
  }
  if (format == 1 && widths != 0) {  // LPCM: 16, 20 and 24 bit samples
    char separator = ' ';
    for (uint8_t bit = 0; bit < 3; bit++) {
      if (widths & (1 << bit)) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "%c%d", separator, 16 + 4 * bit);
        separator = '/';
      }
    }
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "b");
  }
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

// Text from the bus: printable ASCII only, so a newline, an escape or a null cannot break the log line
void Decoder::append_text_() {
  const auto bytes = this->frame_.bytes();
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[");
  for (; this->offset_ < bytes.size() && this->pos_ + 1 < this->size_; this->offset_++) {
    const uint8_t c = bytes[this->offset_];
    // '"' would end the quoted decode early
    this->line_[this->pos_++] = (c >= 0x20 && c <= 0x7E && c != '"') ? static_cast<char>(c) : '.';
  }
  this->offset_ = bytes.size();
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "]");
}

bool Decoder::decode_operand_(Operand operand) {
  const auto bytes = this->frame_.bytes();
  const size_t left = bytes.size() - this->offset_;
  const uint8_t value = bytes[this->offset_];
  switch (operand) {
    case ABORT_REASON:
      this->offset_++;
      this->append_name_(AbortReasons::get_progmem_str(value));
      return true;
    case AUDIO_FORMAT:
      for (; this->offset_ < bytes.size(); this->offset_++)
        this->append_name_(AudioFormats::get_progmem_str(bytes[this->offset_]));
      return true;
    case AUDIO_STATUS: {
      this->offset_++;
      const uint8_t volume = value & 0x7F;
      // Above 100 is reserved, and 0x7F means the volume is unknown
      if (volume > 100) {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[Mute=%d,Vol=?]", value >> 7);
      } else {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[Mute=%d,Vol=%d%%]", value >> 7, volume);
      }
      return true;
    }
    case CEC_VERSION:
      this->offset_++;
      this->append_name_(CecVersions::get_progmem_str(value));
      return true;
    case DEVICE_TYPE:
      this->offset_++;
      this->append_name_(DeviceTypes::get_progmem_str(value));
      return true;
    case DISPLAY_CONTROL:
      this->offset_++;
      this->append_name_(DisplayControls::get_progmem_str(value >> 6));
      return true;
    case FEATURE_OPCODE:
      this->offset_++;
      this->append_name_(OpcodeNames::get_progmem_str(find_opcode(value)));
      return true;
    case OPTIONAL_PHYSICAL_ADDRESS:
    case PHYSICAL_ADDRESS:
      if (left < 2)
        break;
      this->append_physical_address_();
      return true;
    case POWER_STATUS:
      this->offset_++;
      this->append_name_(PowerStatuses::get_progmem_str(value));
      return true;
    case SHORT_AUDIO_DESCRIPTOR:
      if (left < 3)
        break;
      while (bytes.size() - this->offset_ >= 3)
        this->append_short_audio_descriptor_();
      return true;
    case SYSTEM_AUDIO_STATUS:
      this->offset_++;
      this->append_name_(SystemAudioStatuses::get_progmem_str(value));
      return true;
    case TEXT:
      this->append_text_();
      return true;
    case UI_COMMAND:
      this->offset_++;
      this->append_name_(UiCommands::get_progmem_str(value));
      return true;
    case VENDOR_ID: {
      if (left < 3)
        break;
      const uint32_t id = encode_uint24(value, bytes[this->offset_ + 1], bytes[this->offset_ + 2]);
      this->offset_ += 3;
      const size_t index =
          find_sorted<std::size(VENDOR_IDS)>(id, [](size_t i) { return progmem_load(&VENDOR_IDS[i]); });
      if (index < VendorNames::COUNT) {
        this->append_name_(VendorNames::get_progmem_str(index));
      } else {
        this->pos_ = buf_append_printf(this->line_, this->size_, this->pos_, "[ID=%06" PRIx32 "]", id);
      }
      return true;
    }
    default:  // UNDECODED
      this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[.]");
      return false;
  }
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[?]");
  return false;
}

size_t Decoder::decode() {
  this->pos_ =
      buf_append_str_p(this->line_, this->size_, this->pos_,
                       reinterpret_cast<const char *>(AddressNames::get_progmem_str(this->frame_.initiator_addr())));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " to ");
  const uint8_t destination = this->frame_.is_broadcast() ? AddressNames::LAST_INDEX : this->frame_.destination_addr();
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                reinterpret_cast<const char *>(AddressNames::get_progmem_str(destination)));
  if (this->frame_.size() < 2) {
    this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " Ping");
    return this->pos_;
  }

  const size_t index = find_opcode(this->frame_.opcode());
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, " <");
  this->pos_ = buf_append_str_p(this->line_, this->size_, this->pos_,
                                reinterpret_cast<const char *>(OpcodeNames::get_progmem_str(index)));
  this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, ">");
  if (index < std::size(OPCODE_DEFS)) {
    for (const uint8_t &operand_ref : OPCODE_DEFS[index].operands) {
      const uint8_t operand = progmem_read_byte(&operand_ref);
      if (operand == NONE)
        break;
      if (this->offset_ >= this->frame_.size()) {
        if (operand == OPTIONAL_PHYSICAL_ADDRESS) {
          this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[Off]");
        } else {
          this->pos_ = buf_append_str(this->line_, this->size_, this->pos_, "[?]");
        }
        break;
      }
      if (!this->decode_operand_(static_cast<Operand>(operand)))
        break;
    }
  }

  // The line is sized for the longest text, so this only guards against a table that outgrew it
  if (this->pos_ >= this->size_ - 1) {
    this->pos_ = this->size_ - 1;
    memcpy(this->line_ + this->pos_ - 3, "...", 3);
    this->line_[this->pos_] = '\0';
  }
  return this->pos_;
}

}  // namespace esphome::hdmi_cec

#endif
