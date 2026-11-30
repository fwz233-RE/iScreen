import CoreAudio
import Foundation

/// Observe hardware changes without opening any audio device or changing defaults.
final class CoreAudioDevices {
    private let onChange: AudioObjectPropertyListenerBlock
    private var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
                                                     mScope: kAudioObjectPropertyScopeGlobal,
                                                     mElement: kAudioObjectPropertyElementMain)
    private var observing = false

    init(onChange: @escaping () -> Void) {
        self.onChange = { _, _ in onChange() }
        observing = AudioObjectAddPropertyListenerBlock(AudioObjectID(kAudioObjectSystemObject), &address,
                                                         .main, self.onChange) == noErr
    }

    deinit {
        if observing {
            AudioObjectRemovePropertyListenerBlock(AudioObjectID(kAudioObjectSystemObject), &address,
                                                    .main, onChange)
        }
    }
}
