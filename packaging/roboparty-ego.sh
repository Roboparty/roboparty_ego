# RoboParty EGO SDK environment setup (REQ-EGO-SW-ENUM-02 / RL-12 idempotent)
export EGO_SDK_ROOT="/opt/roboparty/ego/sdk"

case ":${LD_LIBRARY_PATH:-}:" in
    *":${EGO_SDK_ROOT}/lib:"*) ;;
    *)
        if [ -n "${LD_LIBRARY_PATH:-}" ]; then
            export LD_LIBRARY_PATH="${EGO_SDK_ROOT}/lib:${LD_LIBRARY_PATH}"
        else
            export LD_LIBRARY_PATH="${EGO_SDK_ROOT}/lib"
        fi
        ;;
esac
