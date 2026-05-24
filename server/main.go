package main

import (
	"encoding/json"
	"log"
	"net/http"
	"sync"
	"time"

	"github.com/gorilla/websocket"
	"github.com/pion/webrtc/v3"
	"github.com/pion/interceptor"
	"github.com/pion/interceptor/pkg/nack"
	"github.com/pion/interceptor/pkg/twcc"
	"github.com/pion/interceptor/pkg/gcc"
)

var (
	upgrader = websocket.Upgrader{
		CheckOrigin: func(r *http.Request) bool {
			return true
		},
	}

	droneConn     *websocket.Conn
	groundStation *websocket.Conn
	connMutex     sync.Mutex

	dronePC     *webrtc.PeerConnection
	groundPC    *webrtc.PeerConnection
	pcMutex     sync.Mutex

	pendingCandidates []webrtc.ICECandidate
)

type Message struct {
	Type      string          `json:"type"`
	Payload   json.RawMessage `json:"payload"`
	Timestamp int64           `json:"timestamp"`
}

type SDPMessage struct {
	SDP string `json:"sdp"`
}

type CandidateMessage struct {
	Candidate     string `json:"candidate"`
	SDPMid        string `json:"sdpMid"`
	SDPMLineIndex uint16 `json:"sdpMLineIndex"`
}

func main() {
	http.HandleFunc("/ws/drone", handleDroneWebSocket)
	http.HandleFunc("/ws/ground", handleGroundStationWebSocket)
	http.HandleFunc("/ws/mavlink", handleMAVLink)
	http.HandleFunc("/health", healthCheck)

	log.Println("Signaling Server starting on :8080")
	log.Println("Endpoints:")
	log.Println("  - /ws/drone      - Drone WebRTC signaling")
	log.Println("  - /ws/ground     - Ground Station WebRTC signaling")
	log.Println("  - /ws/mavlink    - MAVLink command relay")
	log.Println("  - /health        - Health check")

	log.Fatal(http.ListenAndServe(":8080", nil))
}

func healthCheck(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(map[string]string{"status": "ok"})
}

func handleDroneWebSocket(w http.ResponseWriter, r *http.Request) {
	conn, err := upgrader.Upgrade(w, r, nil)
	if err != nil {
		log.Printf("Drone WebSocket upgrade error: %v", err)
		return
	}
	defer conn.Close()

	connMutex.Lock()
	droneConn = conn
	connMutex.Unlock()

	log.Println("Drone connected")

	peerConnection, err := createPeerConnection("drone")
	if err != nil {
		log.Printf("Failed to create peer connection: %v", err)
		return
	}

	pcMutex.Lock()
	dronePC = peerConnection
	pcMutex.Unlock()

	for _, candidate := range pendingCandidates {
		dronePC.AddICECandidate(candidate.ToJSON())
	}
	pendingCandidates = nil

	for {
		var msg Message
		if err := conn.ReadJSON(&msg); err != nil {
			log.Printf("Drone WebSocket read error: %v", err)
			break
		}

		log.Printf("Received from drone: %s", msg.Type)

		switch msg.Type {
		case "offer":
			handleOffer(msg.Payload, "drone")
		case "answer":
			handleAnswer(msg.Payload, "drone")
		case "candidate":
			handleCandidate(msg.Payload, "drone")
		}
	}

	log.Println("Drone disconnected")
}

func handleGroundStationWebSocket(w http.ResponseWriter, r *http.Request) {
	conn, err := upgrader.Upgrade(w, r, nil)
	if err != nil {
		log.Printf("Ground Station WebSocket upgrade error: %v", err)
		return
	}
	defer conn.Close()

	connMutex.Lock()
	groundStation = conn
	connMutex.Unlock()

	log.Println("Ground Station connected")

	peerConnection, err := createPeerConnection("ground")
	if err != nil {
		log.Printf("Failed to create peer connection: %v", err)
		return
	}

	pcMutex.Lock()
	groundPC = peerConnection
	pcMutex.Unlock()

	for {
		var msg Message
		if err := conn.ReadJSON(&msg); err != nil {
			log.Printf("Ground Station WebSocket read error: %v", err)
			break
		}

		log.Printf("Received from ground station: %s", msg.Type)

		switch msg.Type {
		case "offer":
			handleOffer(msg.Payload, "ground")
		case "answer":
			handleAnswer(msg.Payload, "ground")
		case "candidate":
			handleCandidate(msg.Payload, "ground")
		}
	}

	log.Println("Ground Station disconnected")
}

func createPeerConnection(role string) (*webrtc.PeerConnection, error) {
	config := webrtc.Configuration{
		ICEServers: []webrtc.ICEServer{
			{
				URLs: []string{"stun:stun.l.google.com:19302"},
			},
		},
		ICETransportPolicy: webrtc.ICETransportPolicyAll,
	}

	mediaEngine := &webrtc.MediaEngine{}
	if err := mediaEngine.RegisterDefaultCodecs(); err != nil {
		return nil, err
	}

	mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
		Type: "nack",
	})
	mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
		Type: "nack", Parameter: "pli",
	})
	mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
		Type: "goog-remb",
	})
	mediaEngine.RegisterFeedback(webrtc.RTPCodecTypeVideo, webrtc.RTCPFeedback{
		Type: "transport-cc",
	})

	interceptorRegistry := &interceptor.Registry{}

	if err := webrtc.RegisterDefaultInterceptors(mediaEngine, interceptorRegistry); err != nil {
		log.Printf("Warning: Failed to register default interceptors: %v", err)
	}

	nackGenerator, err := nack.NewGeneratorInterceptor()
	if err == nil {
		interceptorRegistry.Add(nackGenerator)
	}

	nackResponder, err := nack.NewResponderInterceptor()
	if err == nil {
		interceptorRegistry.Add(nackResponder)
	}

	twccGenerator, err := twcc.NewSenderInterceptor()
	if err == nil {
		interceptorRegistry.Add(twccGenerator)
	}

	initialBitrate := 1_500_000
	minBitrate := 500_000
	maxBitrate := 3_000_000

	ccf, err := gcc.NewInterceptor(
		gcc.WithInitialBitrate(initialBitrate),
		gcc.WithMinBitrate(minBitrate),
		gcc.WithMaxBitrate(maxBitrate),
	)
	if err == nil {
		interceptorRegistry.Add(ccf)
	}

	settingsEngine := &webrtc.SettingEngine{}
	settingsEngine.SetICETimeouts(
		5*time.Second,
		10*time.Second,
		2*time.Second,
	)

	settingsEngine.SetRTCPMuxPolicy(webrtc.RTCPMuxPolicyRequire)

	api := webrtc.NewAPI(
		webrtc.WithMediaEngine(mediaEngine),
		webrtc.WithInterceptorRegistry(interceptorRegistry),
		webrtc.WithSettingEngine(settingsEngine),
	)

	pc, err := api.NewPeerConnection(config)
	if err != nil {
		return nil, err
	}

	pc.OnICECandidate(func(candidate *webrtc.ICECandidate) {
		if candidate == nil {
			return
		}

		candidateJSON := candidate.ToJSON()
		msg := Message{
			Type: "candidate",
			Payload: marshalCandidate(candidateJSON),
		}

		connMutex.Lock()
		defer connMutex.Unlock()

		if role == "drone" && groundStation != nil {
			groundStation.WriteJSON(msg)
		} else if role == "ground" && droneConn != nil {
			droneConn.WriteJSON(msg)
		}
	})

	pc.OnConnectionStateChange(func(state webrtc.PeerConnectionState) {
		log.Printf("%s Peer Connection State: %s", role, state.String())
	})

	pc.OnTrack(func(track *webrtc.TrackRemote, receiver *webrtc.RTPReceiver) {
		log.Printf("%s received track: %s", role, track.Codec().MimeType)

		if role == "ground" && groundPC != nil {
			return
		}

		if role == "drone" && dronePC != nil {
			localTrack, err := webrtc.NewTrackLocalStaticRTP(
				track.Codec().RTPCodecCapability,
				track.ID(),
				track.StreamID(),
			)
			if err != nil {
				log.Printf("Failed to create local track: %v", err)
				return
			}

			pcMutex.Lock()
			if groundPC != nil {
				_, err = groundPC.AddTrack(localTrack)
				if err != nil {
					log.Printf("Failed to add track to ground: %v", err)
				}
			}
			pcMutex.Unlock()

			go func() {
				buf := make([]byte, 1500)
				for {
					i, _, err := track.Read(buf)
					if err != nil {
						return
					}
					if _, err := localTrack.Write(buf[:i]); err != nil {
						return
					}
				}
			}()
		}
	})

	return pc, nil
}

func handleOffer(payload json.RawMessage, from string) {
	var sdpMsg SDPMessage
	if err := json.Unmarshal(payload, &sdpMsg); err != nil {
		log.Printf("Failed to parse offer: %v", err)
		return
	}

	pcMutex.Lock()
	var targetPC *webrtc.PeerConnection
	if from == "drone" {
		targetPC = groundPC
	} else {
		targetPC = dronePC
	}
	pcMutex.Unlock()

	if targetPC == nil {
		log.Printf("Target peer connection not ready for offer from %s", from)
		return
	}

	offer := webrtc.SessionDescription{
		Type: webrtc.SDPTypeOffer,
		SDP:  sdpMsg.SDP,
	}

	if err := targetPC.SetRemoteDescription(offer); err != nil {
		log.Printf("Failed to set remote description: %v", err)
		return
	}

	answer, err := targetPC.CreateAnswer(nil)
	if err != nil {
		log.Printf("Failed to create answer: %v", err)
		return
	}

	if err := targetPC.SetLocalDescription(answer); err != nil {
		log.Printf("Failed to set local description: %v", err)
		return
	}

	answerPayload, _ := json.Marshal(SDPMessage{SDP: answer.SDP})
	msg := Message{
		Type:    "answer",
		Payload: answerPayload,
	}

	connMutex.Lock()
	if from == "drone" && groundStation != nil {
		groundStation.WriteJSON(msg)
	} else if from == "ground" && droneConn != nil {
		droneConn.WriteJSON(msg)
	}
	connMutex.Unlock()
}

func handleAnswer(payload json.RawMessage, from string) {
	var sdpMsg SDPMessage
	if err := json.Unmarshal(payload, &sdpMsg); err != nil {
		log.Printf("Failed to parse answer: %v", err)
		return
	}

	pcMutex.Lock()
	var targetPC *webrtc.PeerConnection
	if from == "drone" {
		targetPC = groundPC
	} else {
		targetPC = dronePC
	}
	pcMutex.Unlock()

	if targetPC == nil {
		log.Printf("Target peer connection not ready for answer from %s", from)
		return
	}

	answer := webrtc.SessionDescription{
		Type: webrtc.SDPTypeAnswer,
		SDP:  sdpMsg.SDP,
	}

	if err := targetPC.SetRemoteDescription(answer); err != nil {
		log.Printf("Failed to set remote description: %v", err)
	}
}

func handleCandidate(payload json.RawMessage, from string) {
	var candidateMsg CandidateMessage
	if err := json.Unmarshal(payload, &candidateMsg); err != nil {
		log.Printf("Failed to parse candidate: %v", err)
		return
	}

	candidate := webrtc.ICECandidateInit{
		Candidate:     candidateMsg.Candidate,
		SDPMid:        &candidateMsg.SDPMid,
		SDPMLineIndex: &candidateMsg.SDPMLineIndex,
	}

	pcMutex.Lock()
	var targetPC *webrtc.PeerConnection
	if from == "drone" {
		targetPC = groundPC
	} else {
		targetPC = dronePC
	}
	pcMutex.Unlock()

	if targetPC == nil {
		log.Printf("Target peer connection not ready, buffering candidate")
		pc, _ := webrtc.NewICECandidate(candidate)
		if pc != nil {
			pendingCandidates = append(pendingCandidates, *pc)
		}
		return
	}

	if err := targetPC.AddICECandidate(candidate); err != nil {
		log.Printf("Failed to add ICE candidate: %v", err)
	}
}

func marshalCandidate(candidate webrtc.ICECandidate) json.RawMessage {
	msg := CandidateMessage{
		Candidate:     candidate.Candidate,
		SDPMid:        *candidate.SDPMid,
		SDPMLineIndex: *candidate.SDPMLineIndex,
	}
	data, _ := json.Marshal(msg)
	return data
}

func handleMAVLink(w http.ResponseWriter, r *http.Request) {
	conn, err := upgrader.Upgrade(w, r, nil)
	if err != nil {
		log.Printf("MAVLink WebSocket upgrade error: %v", err)
		return
	}
	defer conn.Close()

	log.Println("MAVLink client connected")

	for {
		_, msg, err := conn.ReadMessage()
		if err != nil {
			log.Printf("MAVLink WebSocket read error: %v", err)
			break
		}

		log.Printf("Received MAVLink command (len: %d bytes)", len(msg))

		connMutex.Lock()
		if droneConn != nil {
			mavMsg := Message{
				Type:    "mavlink",
				Payload: msg,
			}
			droneConn.WriteJSON(mavMsg)
		}
		connMutex.Unlock()
	}

	log.Println("MAVLink client disconnected")
}
