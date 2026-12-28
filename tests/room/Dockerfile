# LiveKit's own client, as the others in a call. Used by tools/test-room.sh.
FROM node:24-slim
RUN apt-get update -qq && apt-get install -y -qq ca-certificates > /dev/null && rm -rf /var/lib/apt/lists/*
WORKDIR /peer
RUN npm init -y > /dev/null && npm install --silent @livekit/rtc-node@1.2.4 livekit-server-sdk@2.21.0 matrix-js-sdk@45.4.0
COPY *.mjs ./
