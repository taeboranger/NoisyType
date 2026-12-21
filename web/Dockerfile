FROM nginxinc/nginx-unprivileged:stable-alpine@sha256:f5116ed4606f3eb015dd4a8e28cb9b351476dc0ad4bc6e9f93b19cec130cdf03
COPY web/default.conf /etc/nginx/conf.d/default.conf
COPY web/public/ /srv/site/
COPY docs/images/ /srv/site/images/
COPY docs/audio/ /srv/site/audio/
USER 101:101
EXPOSE 8080
ENTRYPOINT ["nginx", "-g", "daemon off;"]
