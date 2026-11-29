#include "pch.h"
#include "ReplayWindow.h"
#include "RunLog.h"
#include "ui/DiscoveryTour.h"

// ---------------------------------------------------------------------------
// DEV TOOL: GWO_TOUR_SHOT=<folder> with GWO_ATTR_BATCH=<list of match folders>. Each replay window
// opens off every monitor at 1600x900, waits for the match's intro to pass, then pictures the
// replay tour: tour_replay_card.png (the invitation), then tour_replay_01.png .. one per step.
// Test mode: config.ini is never written, so the owner's own tour state is untouched.
// ---------------------------------------------------------------------------

void ReplayWindow::ProcessTourShot()
{
    if (s_tourShotDir.empty() || m_tourShotStage >= 99 || m_liveMode) return;
    if (m_loadingPhase != LoadingPhase::Ready) return;

    const double now = ImGui::GetTime();
    const int steps = tour::StepCount(tour::Tour::Replay);
    auto shoot = [&](const std::string& name) {
        m_tourShotPath = s_tourShotDir / name;
        m_tourShotPending = true;
    };

    // Stage 0: ready. 1: the card. 2 + 2i: go to step i; 3 + 2i: its picture.
    if (m_tourShotStage == 0)
    {
        tour::TestSetMode(true);
        m_tourShotAt = now + 9.0;   // the match plays: its intro card is gone by then
        m_tourShotStage = 1;
        return;
    }
    if (now < m_tourShotAt) return;

    if (m_tourShotStage == 1)
    {
        tour::TestShowCard(tour::Tour::Replay);
        m_tourShotAt = now + 1.0;
        m_tourShotStage = 2;
        return;
    }
    if (m_tourShotStage == 2)
    {
        shoot("tour_replay_card.png");
        m_tourShotStage = 3;
        m_tourShotAt = now + 0.3;
        return;
    }
    const int k = m_tourShotStage - 3;   // 0, 1 = step 0; 2, 3 = step 1; ...
    const int step = k / 2;
    if (step < steps)
    {
        if (k % 2 == 0)
        {
            tour::TestGoTo(tour::Tour::Replay, step);
            m_tourShotAt = now + 0.8;
        }
        else
        {
            char name[64];
            snprintf(name, sizeof(name), "tour_replay_%02d.png", step + 1);
            shoot(name);
            m_tourShotAt = now + 0.3;
        }
        m_tourShotStage++;
        return;
    }
    tour::TestStop();
    tour::TestSetMode(false);
    m_tourShotStage = 99;
    RunLog::Line("tour-shot: %d step(s) pictured for '%s'", steps, m_matchMeta.folder_name.c_str());
}

void ReplayWindow::SaveTourShot()
{
    m_tourShotPending = false;
    DirectX::ScratchImage img;
    if (FAILED(DirectX::CaptureTexture(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext(),
                                       m_deviceResources->GetRenderTarget(), img)))
        return;
    DirectX::SaveToWICFile(*img.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
                           DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), m_tourShotPath.c_str());
    RunLog::Line("tour-shot: picture '%s'", m_tourShotPath.string().c_str());
}
