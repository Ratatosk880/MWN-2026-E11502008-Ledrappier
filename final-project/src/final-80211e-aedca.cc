
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace ns3;

class TimestampPoissonApp : public Application
{
  public:
    TimestampPoissonApp() = default;
    void Setup(Address peer, uint32_t pktSize, double rateBps, uint8_t tos)
    {
        m_peer = peer;
        m_pktSize = pktSize;
        m_rateBps = rateBps;
        m_tos = tos;
    }
    uint64_t GetTxPackets() const { return m_txPackets; }

  private:
    void StartApplication() override
    {
        m_running = true;
        if (!m_socket)
        {
            m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
            m_socket->SetIpTos(m_tos);
            m_socket->Bind();
            m_socket->Connect(m_peer);
        }
        m_expVar = CreateObject<ExponentialRandomVariable>();
        double meanInterArrival = (m_pktSize * 8.0) / m_rateBps;
        m_expVar->SetAttribute("Mean", DoubleValue(meanInterArrival));
        ScheduleNext();
    }

    void StopApplication() override
    {
        m_running = false;
        if (m_sendEvent.IsPending())
        {
            Simulator::Cancel(m_sendEvent);
        }
        if (m_socket)
        {
            m_socket->Close();
        }
    }

    void ScheduleNext()
    {
        if (m_running && m_rateBps > 0.0)
        {
            Time next = Seconds(m_expVar->GetValue());
            m_sendEvent = Simulator::Schedule(next, &TimestampPoissonApp::SendPacket, this);
        }
    }

    void SendPacket()
    {
        SeqTsHeader seqTs;
        seqTs.SetSeq(m_seq++);
        uint32_t payloadSize = (m_pktSize > seqTs.GetSerializedSize())
                                   ? (m_pktSize - seqTs.GetSerializedSize())
                                   : 0;
        Ptr<Packet> pkt = Create<Packet>(payloadSize);
        pkt->AddHeader(seqTs);
        m_socket->Send(pkt);
        m_txPackets++;
        ScheduleNext();
    }

    Ptr<Socket> m_socket;
    Address m_peer;
    uint32_t m_pktSize{512};
    double m_rateBps{0.0};
    uint8_t m_tos{0};
    bool m_running{false};
    uint32_t m_seq{0};
    uint64_t m_txPackets{0};
    EventId m_sendEvent;
    Ptr<ExponentialRandomVariable> m_expVar;
};

class MetricsUdpSink : public Application
{
  public:
    MetricsUdpSink() = default;
    void Setup(uint16_t port, double measureStart)
    {
        m_port = port;
        m_measureStart = measureStart;
    }
    uint64_t GetRxBytes() const { return m_rxBytes; }
    uint64_t GetRxPackets() const { return m_rxPackets; }
    double GetTotalDelaySec() const { return m_totalDelaySec; }

  private:
    void StartApplication() override
    {
        if (!m_socket)
        {
            m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
            m_socket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_port));
            m_socket->SetRecvCallback(MakeCallback(&MetricsUdpSink::HandleRead, this));
        }
    }

    void StopApplication() override
    {
        if (m_socket)
        {
            m_socket->Close();
        }
    }

    void HandleRead(Ptr<Socket> socket)
    {
        Ptr<Packet> packet;
        Address from;
        while ((packet = socket->RecvFrom(from)))
        {
            if (Simulator::Now().GetSeconds() >= m_measureStart)
            {
                uint32_t size = packet->GetSize();
                SeqTsHeader seqTs;
                if (size >= seqTs.GetSerializedSize())
                {
                    packet->RemoveHeader(seqTs);
                    double delay = (Simulator::Now() - seqTs.GetTs()).GetSeconds();
                    if (delay >= 0.0)
                    {
                        m_totalDelaySec += delay;
                    }
                }
                m_rxBytes += size;
                m_rxPackets++;
            }
        }
    }

    Ptr<Socket> m_socket;
    uint16_t m_port{5000};
    double m_measureStart{0.5};
    uint64_t m_rxBytes{0};
    uint64_t m_rxPackets{0};
    double m_totalDelaySec{0.0};
};

struct NodeCollStats
{
    uint64_t txAttempts{0};
    uint64_t txFailed{0};
    double ewmaCollProb{0.0};
};

static std::vector<NodeCollStats> g_stats;

static void
OnMacTx(uint32_t idx, Ptr<const Packet> /*pkt*/)
{
    g_stats[idx].txAttempts++;
}

static void
OnTxFailed(uint32_t idx, Mac48Address /*addr*/)
{
    g_stats[idx].txFailed++;
}

static void
UpdateAdaptiveCw(NetDeviceContainer* allDevs, double intervalSec)
{
    const double alpha = 0.30;      // Facteur de lissage EWMA
    const double collThresh = 0.15; // Seuil de déclenchement de collision
    const double gain = 14.0;       // Sensibilité de mise à l'échelle

    for (uint32_t i = 0; i < allDevs->GetN(); ++i)
    {
        uint64_t att = g_stats[i].txAttempts;
        uint64_t fail = g_stats[i].txFailed;
        g_stats[i].txAttempts = 0;
        g_stats[i].txFailed = 0;

        double instProb = (att + fail > 0) ? static_cast<double>(fail) / (att + fail) : 0.0;
        g_stats[i].ewmaCollProb =
            (1.0 - alpha) * g_stats[i].ewmaCollProb + alpha * instProb;

        double excess = std::max(0.0, g_stats[i].ewmaCollProb - collThresh);
        double scale = std::min(10.0, 1.0 + gain * excess);

        // Préservation stricte de la hiérarchie de priorité : VO < VI < BE <= BK
        uint32_t cwMinVo = std::min<uint32_t>(31, static_cast<uint32_t>(std::round(3.0 * scale)));
        uint32_t cwMaxVo = std::min<uint32_t>(63, static_cast<uint32_t>(std::round(7.0 * scale)));

        uint32_t cwMinVi = std::min<uint32_t>(63, static_cast<uint32_t>(std::round(7.0 * scale)));
        uint32_t cwMaxVi = std::min<uint32_t>(127, static_cast<uint32_t>(std::round(15.0 * scale)));

        uint32_t cwMinBe = std::min<uint32_t>(127, static_cast<uint32_t>(std::round(15.0 * scale)));
        uint32_t cwMinBk = std::min<uint32_t>(255, static_cast<uint32_t>(std::round(15.0 * scale)));

        Ptr<WifiNetDevice> wifiDev = DynamicCast<WifiNetDevice>(allDevs->Get(i));
        Ptr<WifiMac> mac = wifiDev->GetMac();

        mac->GetQosTxop(AC_VO)->SetMinCw(cwMinVo, 0);
        mac->GetQosTxop(AC_VO)->SetMaxCw(cwMaxVo, 0);

        mac->GetQosTxop(AC_VI)->SetMinCw(cwMinVi, 0);
        mac->GetQosTxop(AC_VI)->SetMaxCw(cwMaxVi, 0);

        mac->GetQosTxop(AC_BE)->SetMinCw(cwMinBe, 0);
        mac->GetQosTxop(AC_BK)->SetMinCw(cwMinBk, 0);
    }

    Simulator::Schedule(Seconds(intervalSec), &UpdateAdaptiveCw, allDevs, intervalSec);
}

int
main(int argc, char* argv[])
{
    std::string scenario = "fig9"; // "fig9" (densité) ou "fig8" (charge)
    std::string mode = "static";   // "static" (baseline A4) ou "aedca" (modification)
    double offeredPerAcMbps = 15.0;
    uint32_t nStas = 10;
    double perStaAcMbps = 1.0;
    double simTime = 4.0;
    double warmup = 0.5;
    uint32_t seed = 1;
    uint32_t run = 1;

    CommandLine cmd(__FILE__);
    cmd.AddValue("scenario", "fig9 or fig8", scenario);
    cmd.AddValue("mode", "static or aedca", mode);
    cmd.AddValue("offeredPerAcMbps", "Total offered load per AC in Mb/s (fig8)", offeredPerAcMbps);
    cmd.AddValue("nStas", "Number of transmitting STAs (fig9)", nStas);
    cmd.AddValue("perStaAcMbps", "Offered load per AC per STA in Mb/s (fig9)", perStaAcMbps);
    cmd.AddValue("simTime", "Measurement duration in seconds", simTime);
    cmd.AddValue("seed", "RNG seed", seed);
    cmd.AddValue("run", "RNG run", run);
    cmd.Parse(argc, argv);

    if (scenario == "fig8")
    {
        nStas = 3;
    }

    RngSeedManager::SetSeed(seed);
    RngSeedManager::SetRun(run);

    Config::SetDefault("ns3::WifiRemoteStationManager::RtsCtsThreshold", UintegerValue(999999));
    Config::SetDefault("ns3::WifiRemoteStationManager::FragmentationThreshold",
                       UintegerValue(2346));

    NodeContainer apNode;
    apNode.Create(1);
    NodeContainer staNodes;
    staNodes.Create(nStas);

    YansWifiChannelHelper channel = YansWifiChannelHelper::Default();
    YansWifiPhyHelper phy;
    phy.SetChannel(channel.Create());

    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211a);
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",
                                 StringValue("OfdmRate24Mbps"),
                                 "ControlMode",
                                 StringValue("OfdmRate6Mbps"));

    WifiMacHelper mac;
    Ssid ssid = Ssid("80211e-final");

    mac.SetType("ns3::StaWifiMac",
                "Ssid",
                SsidValue(ssid),
                "QosSupported",
                BooleanValue(true));
    NetDeviceContainer staDevices = wifi.Install(phy, mac, staNodes);

    mac.SetType("ns3::ApWifiMac",
                "Ssid",
                SsidValue(ssid),
                "QosSupported",
                BooleanValue(true),
                "EnableBeaconJitter",
                BooleanValue(false));
    NetDeviceContainer apDevice = wifi.Install(phy, mac, apNode);

    NetDeviceContainer allDevs;
    allDevs.Add(apDevice);
    allDevs.Add(staDevices);

    // Paramètres EDCA initiaux (Table 1 de Mangold et al. pour 802.11a)
    for (uint32_t i = 0; i < allDevs.GetN(); ++i)
    {
        Ptr<WifiNetDevice> wifiDev = DynamicCast<WifiNetDevice>(allDevs.Get(i));
        Ptr<WifiMac> wifiMac = wifiDev->GetMac();

        wifiMac->GetQosTxop(AC_VO)->SetAifsn(2, 0);
        wifiMac->GetQosTxop(AC_VO)->SetMinCw(3, 0);
        wifiMac->GetQosTxop(AC_VO)->SetMaxCw(7, 0);
        wifiMac->GetQosTxop(AC_VO)->SetTxopLimit(MicroSeconds(0), 0);

        wifiMac->GetQosTxop(AC_VI)->SetAifsn(2, 0);
        wifiMac->GetQosTxop(AC_VI)->SetMinCw(7, 0);
        wifiMac->GetQosTxop(AC_VI)->SetMaxCw(15, 0);
        wifiMac->GetQosTxop(AC_VI)->SetTxopLimit(MicroSeconds(0), 0);

        wifiMac->GetQosTxop(AC_BE)->SetAifsn(3, 0);
        wifiMac->GetQosTxop(AC_BE)->SetMinCw(15, 0);
        wifiMac->GetQosTxop(AC_BE)->SetMaxCw(1023, 0);
        wifiMac->GetQosTxop(AC_BE)->SetTxopLimit(MicroSeconds(0), 0);

        wifiMac->GetQosTxop(AC_BK)->SetAifsn(7, 0);
        wifiMac->GetQosTxop(AC_BK)->SetMinCw(15, 0);
        wifiMac->GetQosTxop(AC_BK)->SetMaxCw(1023, 0);
        wifiMac->GetQosTxop(AC_BK)->SetTxopLimit(MicroSeconds(0), 0);
    }

    if (mode == "aedca")
    {
        g_stats.assign(allDevs.GetN(), NodeCollStats{});
        for (uint32_t i = 0; i < allDevs.GetN(); ++i)
        {
            Ptr<WifiNetDevice> wifiDev = DynamicCast<WifiNetDevice>(allDevs.Get(i));
            wifiDev->GetMac()->TraceConnectWithoutContext("MacTx",
                                                          MakeBoundCallback(&OnMacTx, i));
            wifiDev->GetRemoteStationManager()->TraceConnectWithoutContext(
                "MacTxDataFailed",
                MakeBoundCallback(&OnTxFailed, i));
        }
        Simulator::Schedule(Seconds(0.1), &UpdateAdaptiveCw, &allDevs, 0.1);
    }

    MobilityHelper mobility;
    Ptr<ListPositionAllocator> posAlloc = CreateObject<ListPositionAllocator>();
    posAlloc->Add(Vector(0.0, 0.0, 0.0));
    const double radius = 10.0;
    for (uint32_t i = 0; i < nStas; ++i)
    {
        double angle = 2.0 * M_PI * i / nStas;
        posAlloc->Add(Vector(radius * std::cos(angle), radius * std::sin(angle), 0.0));
    }
    mobility.SetPositionAllocator(posAlloc);
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.Install(apNode);
    mobility.Install(staNodes);

    InternetStackHelper stack;
    stack.Install(apNode);
    stack.Install(staNodes);

    Ipv4AddressHelper address;
    address.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer apInterface = address.Assign(apDevice);
    Ipv4InterfaceContainer staInterfaces = address.Assign(staDevices);

    const uint8_t tosValues[4] = {0xC0, 0x80, 0x00, 0x20};
    const uint32_t pktSize = 512;

    std::vector<std::vector<Ptr<MetricsUdpSink>>> sinks(4);
    std::vector<std::vector<Ptr<TimestampPoissonApp>>> sources(4);
    uint16_t basePort = 5000;

    for (uint32_t i = 0; i < nStas; ++i)
    {
        for (uint32_t ac = 0; ac < 4; ++ac)
        {
            uint16_t port = basePort + i * 10 + ac;
            Ptr<Node> sender = (scenario == "fig8") ? apNode.Get(0) : staNodes.Get(i);
            Ptr<Node> receiver = (scenario == "fig8") ? staNodes.Get(i) : apNode.Get(0);
            Ipv4Address dstIp =
                (scenario == "fig8") ? staInterfaces.GetAddress(i) : apInterface.GetAddress(0);

            Ptr<MetricsUdpSink> sink = CreateObject<MetricsUdpSink>();
            sink->Setup(port, warmup);
            receiver->AddApplication(sink);
            sink->SetStartTime(Seconds(0.0));
            sink->SetStopTime(Seconds(warmup + simTime + 0.5));
            sinks[ac].push_back(sink);

            double streamRateBps = (scenario == "fig8")
                                       ? (offeredPerAcMbps * 1e6 / nStas)
                                       : (perStaAcMbps * 1e6);

            Ptr<TimestampPoissonApp> app = CreateObject<TimestampPoissonApp>();
            app->Setup(InetSocketAddress(dstIp, port), pktSize, streamRateBps, tosValues[ac]);
            sender->AddApplication(app);
            app->SetStartTime(Seconds(warmup));
            app->SetStopTime(Seconds(warmup + simTime));
            sources[ac].push_back(app);
        }
    }

    Simulator::Stop(Seconds(warmup + simTime + 0.5));
    Simulator::Run();

    double thrMbps[4] = {0.0};
    double delayMs[4] = {0.0};
    double lossPct[4] = {0.0};

    for (uint32_t ac = 0; ac < 4; ++ac)
    {
        uint64_t totalBytes = 0;
        uint64_t totalRxPkts = 0;
        uint64_t totalTxPkts = 0;
        double totalDelay = 0.0;

        for (size_t k = 0; k < sinks[ac].size(); ++k)
        {
            totalBytes += sinks[ac][k]->GetRxBytes();
            totalRxPkts += sinks[ac][k]->GetRxPackets();
            totalDelay += sinks[ac][k]->GetTotalDelaySec();
            totalTxPkts += sources[ac][k]->GetTxPackets();
        }
        thrMbps[ac] = (totalBytes * 8.0) / (simTime * 1e6);
        delayMs[ac] = (totalRxPkts > 0) ? (totalDelay / totalRxPkts) * 1000.0 : 0.0;
        lossPct[ac] = (totalTxPkts > 0 && totalTxPkts >= totalRxPkts)
                          ? (100.0 * (totalTxPkts - totalRxPkts) / totalTxPkts)
                          : 0.0;
    }

    double xVal = (scenario == "fig8") ? offeredPerAcMbps : static_cast<double>(nStas);
    // Format CSV : scenario,mode,x,seed,run,thr_VO,thr_VI,thr_BE,thr_BK,del_VO,del_VI,del_BE,del_BK,loss_VO,loss_VI,loss_BE,loss_BK
    std::cout << scenario << "," << mode << "," << xVal << "," << seed << "," << run;
    for (int ac = 0; ac < 4; ++ac) std::cout << "," << thrMbps[ac];
    for (int ac = 0; ac < 4; ++ac) std::cout << "," << delayMs[ac];
    for (int ac = 0; ac < 4; ++ac) std::cout << "," << lossPct[ac];
    std::cout << std::endl;

    Simulator::Destroy();
    return 0;
}

